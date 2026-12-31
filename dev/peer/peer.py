"""Opt-in Windows HELIX peer bridge. One trusted workspace per pairing."""
import argparse
import asyncio
import getpass
import json
import os
from pathlib import Path
import secrets
import socket
import sqlite3
import sys
import time
import uuid

import win32cred as cred
from noise.connection import NoiseConnection

PORT = 47831


def target(pair):
    return "HELIX/peer/" + str(uuid.UUID(pair))


def save(record):
    cred.CredWrite(dict(Type=cred.CRED_TYPE_GENERIC, TargetName=target(record["pair"]),
                        UserName="HELIX", CredentialBlob=json.dumps(record),
                        Persist=cred.CRED_PERSIST_LOCAL_MACHINE), 0)


def load(pair):
    data = cred.CredRead(target(pair), cred.CRED_TYPE_GENERIC, 0)
    return json.loads(data["CredentialBlob"].decode("utf-16-le"))


def revoke(pair):
    cred.CredDelete(target(pair), cred.CRED_TYPE_GENERIC, 0)


class Invitation:
    def __init__(self):
        self.pin = f"{secrets.randbelow(10**8):08d}"
        self.deadline = time.monotonic() + 120
        self.left = 3

    def begin(self):
        if not self.left or time.monotonic() >= self.deadline:
            raise PermissionError("Invitation closed")
        self.left -= 1

    def accept(self, pin):
        if not self.pin or time.monotonic() >= self.deadline or not secrets.compare_digest(self.pin, pin):
            raise PermissionError("Invitation rejected")
        self.pin = None
        self.left = 0


class Channel:
    def __init__(self, reader, writer):
        self.reader, self.writer = reader, writer

    async def put(self, data):
        self.writer.write(len(data).to_bytes(2, "big") + data)
        await self.writer.drain()

    async def get(self):
        size = int.from_bytes(await self.reader.readexactly(2), "big")
        return await self.reader.readexactly(size)

    async def connect(self, client, record=None):
        pattern = b"NNpsk0" if record else b"NN"
        n = self.noise = NoiseConnection.from_name(b"Noise_" + pattern + b"_25519_ChaChaPoly_SHA256")
        n.set_prologue(b"HELIX/1/" + (record["pair"].encode() if record else b"pair"))
        if record:
            n.set_psks(bytes.fromhex(record["key"]))
        if client:
            n.set_as_initiator()
        else:
            n.set_as_responder()
        n.start_handshake()
        if client:
            await self.put(n.write_message())
            n.read_message(await self.get())
        else:
            n.read_message(await self.get())
            await self.put(n.write_message())
        return n.get_handshake_hash()[:16].hex()

    async def send(self, **msg):
        await self.put(self.noise.encrypt(json.dumps(msg, ensure_ascii=False).encode()))

    async def recv(self):
        return json.loads(self.noise.decrypt(await self.get()))


async def prompt(label, secret=False):
    # A blocked console read must not keep an expired invitation alive.
    import threading
    loop = asyncio.get_running_loop()
    result = loop.create_future()

    def read():
        try:
            value = (getpass.getpass if secret else input)(label)
        except (EOFError, OSError):
            value = ""
        if not loop.is_closed():
            loop.call_soon_threadsafe(lambda: None if result.done() else result.set_result(value))

    threading.Thread(target=read, daemon=True).start()
    return await result


async def confirm(code, peer, scope):
    print("Remote device", ascii(peer), "| read-only review of", ascii(scope), flush=True)
    print("Verify the SAME fingerprint on both screens:", code, flush=True)
    if await prompt("If identical, enter the last 8 characters from the other screen: ") != code[-8:]:
        raise PermissionError("Declined")


async def host(ch, root, invite):
    code = await ch.connect(False)
    await ch.send(name=socket.gethostname(), scope=root.name)
    name = (await ch.recv())["name"]
    await confirm(code, name, str(root))
    await ch.send(confirmed=True)
    invite.accept((await ch.recv())["pin"])
    pair = str(uuid.UUID(hex=code))
    key = secrets.token_hex(32)
    await ch.send(pair=pair, key=key)
    if (await ch.recv()) != {"stored": pair}:
        raise PermissionError("Unconfirmed")
    save(dict(pair=pair, key=key, role="host", peer=name, root=str(root), scope=root.name))
    print("Paired", pair, flush=True)
    await ch.send(ready=pair)


async def join(ch):
    code = await ch.connect(True)
    info = await ch.recv()
    await ch.send(name=socket.gethostname())
    await confirm(code, info["name"], info["scope"])
    if await ch.recv() != {"confirmed": True}:
        raise PermissionError("Host declined")
    await ch.send(pin=await prompt("Host PIN: ", True))
    data = await ch.recv()
    pair = str(uuid.UUID(hex=code))
    if data["pair"] != pair:
        raise PermissionError("Wrong pairing")
    save(dict(pair=pair, key=data["key"], role="client", peer=info["name"], scope=info["scope"]))
    await ch.send(stored=pair)
    print("Saved pairing", pair, flush=True)
    if await ch.recv() != {"ready": pair}:
        raise PermissionError("Host did not acknowledge")


def claim(pair, task):
    folder = Path(os.environ["LOCALAPPDATA"]) / "HELIX" / "peer"
    folder.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(folder / "tasks.db")
    try:
        with db:
            db.execute("CREATE TABLE IF NOT EXISTS tasks(pair TEXT,id TEXT,PRIMARY KEY(pair,id))")
            db.execute("INSERT INTO tasks VALUES (?,?)", (pair, task))
    finally:
        db.close()


async def worker(args, root, text):
    process = await asyncio.create_subprocess_exec(
        str(args.cli), "--delegate", "--model", str(args.model), "--workspace", str(root),
        cwd=args.cli.parent, stdin=-1, stdout=-1, stderr=asyncio.subprocess.DEVNULL)
    try:
        process.stdin.write(text)
        await process.stdin.drain()
        process.stdin.close()
        out = bytearray()
        while block := await process.stdout.read(8192):
            out.extend(block)
            if len(out) > 1024 * 1024:
                raise ValueError("Worker output exceeded limit")
        result = out.replace(b"\r\n", b"\n").partition(b"\nHELIX_RESULT\n")[2]
        if await process.wait() or not result or len(result) > 48000:
            raise ValueError("Worker failed")
        return result.decode("utf8", "replace")
    finally:
        if process.returncode is None:
            process.kill()
            await process.wait()


async def serve(ch, record, args):
    pair = record["pair"]
    async with asyncio.timeout(10):
        await ch.connect(False, record)
        msg = await ch.recv()
    task = str(uuid.UUID(msg["id"]))
    text = msg["task"].encode()
    if (msg != dict(id=task, task=msg["task"], pair=pair, scope=record["scope"], hops=0)
            or not text.strip() or len(text) > 16384 or b"\0" in text or b"\x1a" in text):
        raise PermissionError("Invalid delegation")
    root = Path(record["root"])
    if root.resolve(strict=True) != root or load(pair) != record:
        raise PermissionError("Trust or workspace changed")
    try:
        claim(pair, task)
    except sqlite3.IntegrityError:
        return await ch.send(id=task, status="duplicate")
    await ch.send(id=task, status="accepted")
    job = asyncio.create_task(worker(args, root, text))
    control = asyncio.create_task(ch.recv())
    started = time.monotonic()
    try:
        while True:
            done, _ = await asyncio.wait([job, control], timeout=1, return_when=asyncio.FIRST_COMPLETED)
            if load(pair) != record:
                raise PermissionError("Revoked")
            if control in done:
                if control.result() != {"cancel": task}:
                    raise PermissionError("Unexpected control")
                job.cancel()
                await asyncio.gather(job, return_exceptions=True)
                return await ch.send(id=task, status="cancelled")
            if job in done:
                if job.exception():
                    return await ch.send(id=task, status="failed")
                return await ch.send(id=task, status="done", result=job.result())
            await ch.send(id=task, status="running", seconds=int(time.monotonic() - started))
    finally:
        job.cancel()
        control.cancel()
        await asyncio.gather(job, control, return_exceptions=True)


async def delegate(ch, record, args):
    task = str(uuid.UUID(args.id) if args.id else uuid.uuid4())
    print("Task", task, "on", ascii(record["peer"]), "scope", ascii(record["scope"]), flush=True)
    await ch.connect(True, record)
    await ch.send(id=task, task=args.task, pair=record["pair"], scope=record["scope"], hops=0)
    try:
        while True:
            msg = await ch.recv()
            if msg["id"] != task or load(record["pair"]) != record:
                raise PermissionError("Unexpected task or revoked trust")
            print(json.dumps(msg, ensure_ascii=True), flush=True)
            if msg["status"] == "done":
                return
            if msg["status"] != "accepted" and msg["status"] != "running":
                raise RuntimeError("Review did not complete")
    except asyncio.CancelledError:
        await ch.send(cancel=task)
        raise


async def run(a):
    record = load(a.pair) if hasattr(a, "pair") else None
    if record and record["role"] != ("host" if a.action == "serve" else "client"):
        raise PermissionError("Invalid pairing direction")
    if a.action in ("join", "review"):
        async with asyncio.timeout(150):
            ch = Channel(*await asyncio.open_connection(a.address, a.port))
            try:
                await (join(ch) if not record else delegate(ch, record, a))
            finally:
                ch.writer.close()
        return

    invite = None
    if not record:
        root = a.workspace.resolve(strict=True)
        if not root.is_dir() or not root.name:
            raise ValueError("Invalid workspace")
        invite = Invitation()
    else:
        a.cli = a.cli.resolve(strict=True)
        if a.model.startswith("lmstudio:"):
            if not a.model[9:].strip():
                raise ValueError("Missing LM Studio model ID")
        else:
            a.model = Path(a.model).resolve(strict=True)
            if not a.model.is_file():
                raise ValueError("Model file required")
        if not a.cli.is_file() or a.cli.suffix.lower() != ".exe":
            raise ValueError("Invalid worker or model")
        print("Serving", ascii(record["peer"]), "read-only", ascii(record["root"]))

    with socket.socket() as sock:
        sock.bind((a.bind, a.port))
        sock.listen(1)
        sock.setblocking(False)
        print("Listening", sock.getsockname(), flush=True)
        if invite:
            print("Single-use PIN (120 seconds, 3 attempts)", invite.pin, flush=True)
        while True:
            if invite:
                invite.begin()
            else:
                if load(a.pair) != record:
                    raise PermissionError("Revoked")
            async with asyncio.timeout(invite.deadline - time.monotonic() if invite else None):
                try:
                    async with asyncio.timeout(None if invite else 2):
                        conn, _ = await asyncio.get_running_loop().sock_accept(sock)
                except TimeoutError:
                    if invite:
                        raise
                    continue
                ch = Channel(*await asyncio.open_connection(sock=conn))
                try:
                    async with asyncio.timeout(120 if invite else 135):
                        if invite:
                            return await host(ch, root, invite)
                        await serve(ch, record, a)
                except Exception as exc:
                    print("Session closed:", type(exc).__name__, flush=True)
                finally:
                    ch.writer.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    for name in ("host", "join", "serve", "review", "revoke"):
        p = commands.add_parser(name)
        if name in ("serve", "review", "revoke"):
            p.add_argument("pair")
        if name == "revoke":
            continue
        p.add_argument("--port", type=int, default=PORT)
        if name in ("host", "serve"):
            p.add_argument("--bind", default="127.0.0.1")
        else:
            p.add_argument("address")
        if name == "host":
            p.add_argument("workspace", type=Path)
        if name == "serve":
            p.add_argument("--cli", type=Path, required=True)
            p.add_argument("--model", required=True, help="Local Basalt pack or lmstudio:MODEL_ID")
        if name == "review":
            p.add_argument("task")
            p.add_argument("--id")
    a = parser.parse_args()
    if a.action == "revoke":
        revoke(a.pair)
    else:
        asyncio.run(run(a))


if __name__ == "__main__":
    try:
        main()
    except (Exception, KeyboardInterrupt) as exc:
        sys.exit("Peer operation stopped: " + type(exc).__name__)
