"""Operator password and signed, short lived session helpers."""

import base64
import binascii
from datetime import datetime, timezone
import hashlib
import hmac
import json
import os
from pathlib import Path
import secrets


def password_hash(password: str) -> str:
    salt = os.urandom(16)
    digest = hashlib.scrypt(password.encode(), salt=salt, n=16384, r=8, p=1)
    return "scrypt:16384:8:1:" + salt.hex() + ":" + digest.hex()


def verify_password(password: str, encoded: str) -> bool:
    try:
        scheme, n, r, p, salt, expected = encoded.split(":")
        if scheme != "scrypt":
            return False
        actual = hashlib.scrypt(password.encode(), salt=bytes.fromhex(salt),
                                n=int(n), r=int(r), p=int(p))
        return hmac.compare_digest(actual, bytes.fromhex(expected))
    except (ValueError, TypeError):
        return False


def operator_valid(path: Path, username: str, password: str) -> bool:
    try:
        users = json.loads(path.read_text(encoding="utf-8"))
        encoded = users.get(username, "")
    except (OSError, ValueError):
        encoded = ""
    # Do a hash even for unknown users to reduce username timing leakage.
    return verify_password(password, encoded or DUMMY_HASH) and bool(encoded)


def _b64(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def _decode(data: str) -> bytes:
    return base64.urlsafe_b64decode(data + "=" * (-len(data) % 4))


def make_session(secret: str, username: str) -> tuple[str, str]:
    csrf = secrets.token_urlsafe(24)
    payload = {"user": username, "csrf": csrf,
               "exp": int(datetime.now(timezone.utc).timestamp()) + 8 * 3600}
    body = _b64(json.dumps(payload, separators=(",", ":")).encode())
    signature = _b64(hmac.new(secret.encode(), body.encode(), hashlib.sha256).digest())
    return body + "." + signature, csrf


def read_session(secret: str, token: str | None) -> dict | None:
    if not token or len(secret) < 32:
        return None
    try:
        body, signature = token.split(".", 1)
        expected = _b64(hmac.new(secret.encode(), body.encode(), hashlib.sha256).digest())
        if not hmac.compare_digest(signature, expected):
            return None
        payload = json.loads(_decode(body))
        if int(payload["exp"]) <= int(datetime.now(timezone.utc).timestamp()):
            return None
        if not isinstance(payload["user"], str) or not isinstance(payload["csrf"], str):
            return None
        return payload
    except (ValueError, KeyError, TypeError, binascii.Error):
        return None


# Fixed work factor; never stored as an actual operator credential.
DUMMY_HASH = "scrypt:16384:8:1:00000000000000000000000000000000:" + hashlib.scrypt(
    b"not-a-password", salt=bytes(16), n=16384, r=8, p=1
).hex()
