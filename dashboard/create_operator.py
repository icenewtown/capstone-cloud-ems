"""Create a local operator credential without printing or committing a password."""

from getpass import getpass
import json
import os
from pathlib import Path
import re
import sys

from app.auth import password_hash


def main() -> int:
    if len(sys.argv) != 3 or not re.fullmatch(r"[A-Za-z0-9_.-]{3,40}", sys.argv[1]):
        print("Usage: python create_operator.py <username> <operators-file>", file=sys.stderr)
        return 2
    username, path = sys.argv[1], Path(sys.argv[2])
    password = getpass("New operator password: ")
    if len(password) < 16 or password != getpass("Confirm password: "):
        print("Password must be at least 16 characters and match confirmation.", file=sys.stderr)
        return 2
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        users = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        users = {}
    users[username] = password_hash(password)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(users, indent=2) + "\n", encoding="utf-8")
    if os.name != "nt":
        os.chmod(tmp, 0o600)
    tmp.replace(path)
    print(f"Operator {username} saved in {path}; keep this file outside Git.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
