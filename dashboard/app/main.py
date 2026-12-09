"""Public read-only dashboard and separately authenticated operator API."""

from contextlib import asynccontextmanager
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import re
import secrets
import uuid
import asyncio
from collections import deque
from threading import Lock
from time import monotonic
from typing import Literal

from fastapi import Depends, FastAPI, HTTPException, Request, Response
from fastapi.responses import JSONResponse, StreamingResponse
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

from .auth import make_session, operator_valid, read_session
from .config import Settings
from .core import DashboardCore
from .experiments import load_experiments
from .diagnostics import diagnostic_snapshot
from .live_overview import live_overview_snapshot
from .mqtt_link import BrokerLink
from .simulation import load_simulation
from .store import Store


class Login(BaseModel):
    username: str = Field(min_length=3, max_length=40)
    password: str = Field(min_length=1, max_length=512)


class CommandRequest(BaseModel):
    device_id: str
    mode: Literal["CHARGE", "STOP"]
    target_power_w: float
    idempotency_key: str = Field(min_length=8, max_length=64)
    confirmed: bool


def create_app(settings: Settings | None = None, *, start_mqtt: bool = True) -> FastAPI:
    settings = settings or Settings.from_env()
    store = Store(settings.data_dir / "dashboard.db")
    core = DashboardCore(settings, store)
    broker = BrokerLink(settings, core)
    login_attempts: dict[str, deque[float]] = {}
    login_lock = Lock()

    @asynccontextmanager
    async def lifespan(app: FastAPI):
        if start_mqtt:
            broker.start()
        yield
        broker.stop()

    app = FastAPI(title="CAPSTONE Dashboard", docs_url=None, redoc_url=None,
                  openapi_url=None, lifespan=lifespan)
    app.state.settings = settings
    app.state.store = store
    app.state.core = core
    app.state.broker = broker

    def same_origin(request: Request) -> None:
        origin = request.headers.get("origin")
        host = request.headers.get("host", "")
        scheme = "https" if settings.secure_cookie else "http"
        if not origin or origin != f"{scheme}://{host}":
            raise HTTPException(403, "invalid_origin")

    def session(request: Request) -> dict:
        value = read_session(settings.session_secret, request.cookies.get("capstone_session"))
        if value is None:
            raise HTTPException(401, "operator_login_required")
        return value

    def mutable_session(request: Request, user: dict = Depends(session)) -> dict:
        same_origin(request)
        csrf = request.headers.get("x-csrf-token", "")
        if not secrets.compare_digest(csrf, user["csrf"]):
            raise HTTPException(403, "invalid_csrf")
        return user

    @app.middleware("http")
    async def no_store(request: Request, call_next):
        response = await call_next(request)
        if request.url.path.startswith("/api/"):
            response.headers["Cache-Control"] = "no-store"
        response.headers["X-Content-Type-Options"] = "nosniff"
        response.headers["X-Frame-Options"] = "DENY"
        response.headers["Referrer-Policy"] = "no-referrer"
        return response

    @app.get("/health")
    def health():
        return {"ok": True, "mqtt_connected": broker.client.is_connected(),
                "control_enabled": settings.controls_enabled}

    @app.get("/api/public/snapshot")
    def snapshot():
        return core.snapshot()

    @app.get("/api/public/history")
    def history(device_id: str, minutes: int = 60):
        if device_id not in settings.device_ids or minutes < 1 or minutes > 1440:
            raise HTTPException(400, "invalid_history_request")
        return {"source": "verified_device_telemetry", "points": core.history(device_id, minutes)}

    @app.get("/api/public/simulation")
    def simulation():
        return load_simulation(str(settings.simulation_csv))

    @app.get("/api/public/experiments")
    def experiments():
        return load_experiments()

    @app.get("/api/public/diagnostics")
    def diagnostics():
        return diagnostic_snapshot(core, broker)

    @app.get("/api/public/live-overview")
    def live_overview():
        return live_overview_snapshot(core, broker)

    @app.get("/api/public/stream")
    async def stream(request: Request):
        async def events():
            while not await request.is_disconnected():
                yield "event: snapshot\ndata: " + json.dumps(core.snapshot(), separators=(",", ":")) + "\n\n"
                await asyncio.sleep(1.5)
        return StreamingResponse(events(), media_type="text/event-stream",
                                 headers={"Cache-Control": "no-cache", "X-Accel-Buffering": "no"})

    @app.post("/api/login")
    def login(body: Login, request: Request, response: Response):
        same_origin(request)
        identity = f"{request.client.host if request.client else 'unknown'}:{body.username}"
        with login_lock:
            if len(login_attempts) > 2048:
                cutoff = monotonic() - 900
                for key in list(login_attempts):
                    if not login_attempts[key] or login_attempts[key][-1] < cutoff:
                        login_attempts.pop(key, None)
            attempts = login_attempts.setdefault(identity, deque())
            while attempts and monotonic() - attempts[0] > 900:
                attempts.popleft()
            if len(attempts) >= 5:
                raise HTTPException(429, "too_many_login_attempts")
        if len(settings.session_secret) < 32 or not operator_valid(
                settings.operators_file, body.username, body.password):
            with login_lock:
                login_attempts[identity].append(monotonic())
            raise HTTPException(401, "invalid_credentials")
        with login_lock:
            login_attempts.pop(identity, None)
        token, csrf = make_session(settings.session_secret, body.username)
        response.set_cookie("capstone_session", token, max_age=8 * 3600, httponly=True,
                            secure=settings.secure_cookie, samesite="strict", path="/")
        return {"username": body.username, "csrf": csrf}

    @app.get("/api/session")
    def get_session(user: dict = Depends(session)):
        return {"username": user["user"], "csrf": user["csrf"]}

    @app.post("/api/logout")
    def logout(response: Response, user: dict = Depends(mutable_session)):
        response.delete_cookie("capstone_session", path="/")
        return {"ok": True}

    @app.get("/api/operator/readiness")
    def readiness(user: dict = Depends(session)):
        return {"device_id": settings.control_device_id,
                "blocker": core.control_blocker(),
                "stop_available": settings.controls_enabled,
                "max_charge_w": settings.max_charge_w if settings.controls_enabled else None}

    @app.get("/api/operator/commands")
    def commands(user: dict = Depends(session)):
        store.expire_commands()
        return {"commands": store.recent_commands()}

    @app.post("/api/operator/command")
    def command(body: CommandRequest, user: dict = Depends(mutable_session)):
        if not body.confirmed or body.device_id != settings.control_device_id:
            raise HTTPException(400, "invalid_target_or_confirmation")
        if not re.fullmatch(r"[A-Za-z0-9_-]{8,64}", body.idempotency_key):
            raise HTTPException(400, "invalid_idempotency_key")
        existing = store.command_by_key(body.idempotency_key)
        if existing:
            if existing["issued_by"] != user["user"]:
                raise HTTPException(409, "idempotency_key_in_use")
            return existing
        if not settings.controls_enabled:
            raise HTTPException(423, "server_control_disabled")
        if body.mode == "CHARGE":
            blocker = core.control_blocker()
            if blocker:
                raise HTTPException(423, blocker)
            if not (0 < body.target_power_w <= settings.max_charge_w):
                raise HTTPException(400, "power_out_of_range")
        elif body.target_power_w != 0:
            raise HTTPException(400, "stop_target_must_be_zero")
        now = datetime.now(timezone.utc)
        payload = {
            "schema_version": 1,
            "device_id": settings.control_device_id,
            "command_id": str(uuid.uuid4()),
            "issued_at_utc": now.isoformat(timespec="milliseconds").replace("+00:00", "Z"),
            "expires_at_utc": (now + timedelta(seconds=5)).isoformat(timespec="milliseconds").replace("+00:00", "Z"),
            "mode": body.mode,
            "target_power_w": body.target_power_w,
        }
        if not store.create_command(payload, user["user"], body.idempotency_key):
            raise HTTPException(409, "duplicate_command")
        outcome = broker.publish(settings.control_device_id, payload)
        if outcome == "not_sent":
            store.update_command(payload["command_id"], "publish_failed", "broker_unavailable")
            current = store.command_by_key(body.idempotency_key)
            if current["status"] == "publish_failed":
                raise HTTPException(503, "broker_unavailable")
            return current
        if outcome == "unknown":
            store.update_command(payload["command_id"], "publish_unknown", "mqtt_puback_timeout")
        elif outcome == "published":
            store.update_command(payload["command_id"], "published")
        else:
            raise RuntimeError("Unexpected broker publish outcome")
        return store.command_by_key(body.idempotency_key)

    dist = Path(__file__).resolve().parents[1] / "frontend" / "dist"
    if dist.is_dir():
        app.mount("/", StaticFiles(directory=dist, html=True), name="frontend")
    else:
        @app.get("/")
        def not_built():
            return JSONResponse({"message": "Frontend build not installed"}, status_code=503)
    return app


app = create_app()
