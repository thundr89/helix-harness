import asyncio
from contextlib import asynccontextmanager
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch, AsyncMock
import uuid

import pywintypes
import peer


@asynccontextmanager
async def channels(timeout=7):
    ready = asyncio.get_running_loop().create_future()
    server = await asyncio.start_server(lambda r, w: ready.set_result(peer.Channel(r, w)), "127.0.0.1", 0)
    async with server:
        client = peer.Channel(*await asyncio.open_connection(*server.sockets[0].getsockname()))
        host = await ready
        try:
            async with asyncio.timeout(timeout):
                yield host, client
        finally:
            client.writer.close()
            host.writer.close()


class PeerTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()
        self.record = dict(pair=str(uuid.uuid4()), key=os.urandom(32).hex(), role="host",
                           root=str(self.root), scope=self.root.name, peer="test")
        env = patch.dict(os.environ, LOCALAPPDATA=folder.name)
        env.start()
        self.addCleanup(env.stop)
        self.msg = dict(id=str(uuid.uuid4()), task="read", pair=self.record["pair"],
                        scope=self.record["scope"], hops=0)

    def test_expiry_attempts_reuse(self):
        invite = peer.Invitation()
        for i in range(3):
            invite.begin()
            with self.assertRaises(PermissionError):
                invite.accept("wrong")
        with self.assertRaises(PermissionError):
            invite.begin()
        invite = peer.Invitation()
        pin = invite.pin
        invite.begin()
        invite.accept(pin)
        with self.assertRaises(PermissionError):
            invite.accept(pin)
        invite = peer.Invitation()
        invite.begin()
        invite.deadline = 0
        with self.assertRaises(PermissionError):
            invite.accept(invite.pin)

    def test_windows_credential(self):
        pair = self.record["pair"]
        peer.save(self.record)
        try:
            self.assertEqual(self.record, peer.load(pair))
        finally:
            peer.revoke(pair)
        with self.assertRaises(pywintypes.error):
            peer.load(pair)

    async def test_pairing(self):
        invite = peer.Invitation()
        with patch.object(peer, "confirm", new_callable=AsyncMock) as confirm, \
             patch.object(peer, "prompt", AsyncMock(return_value=invite.pin)), \
             patch.object(peer, "save") as save:
            async with channels() as (h, c):
                await asyncio.gather(peer.host(h, self.root, invite), peer.join(c))
            self.assertEqual(confirm.await_count, 2)
            self.assertEqual(*(call.args[0] for call in confirm.await_args_list))
            a, b = [call.args[0] for call in save.call_args_list]
            self.assertEqual(a["pair"], b["pair"])
            self.assertEqual(a["key"], b["key"])
            self.assertNotIn("root", a)

    async def test_wrong_device(self):
        async with channels() as (h, c):
            task = asyncio.create_task(c.connect(True, dict(self.record, key=os.urandom(32).hex())))
            try:
                from cryptography.exceptions import InvalidTag
                with self.assertRaises(InvalidTag):
                    await h.connect(False, self.record)
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    @asynccontextmanager
    async def request(self):
        async with channels() as (h, c):
            task = asyncio.create_task(peer.serve(h, self.record, None))
            try:
                await c.connect(True, self.record)
                await c.send(**self.msg)
                yield task, c
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    async def test_result_duplicate_and_scope(self):
        with patch.object(peer, "load", return_value=self.record), \
             patch.object(peer, "worker", AsyncMock(return_value="answer")) as job:
            async with self.request() as (task, c):
                self.assertEqual((await c.recv())["status"], "accepted")
                self.assertEqual((await c.recv())["result"], "answer")
                await task
            job.assert_awaited_once_with(None, self.root, b"read")
            async with self.request() as (task, c):
                self.assertEqual((await c.recv())["status"], "duplicate")
            for key, value in [("scope", "other"), ("hops", 1)]:
                with patch.dict(self.msg, {key: value}):
                    async with self.request() as (task, c):
                        with self.assertRaises(PermissionError):
                            await task
            self.assertEqual(job.await_count, 1)

    async def test_cli_failure(self):
        from types import SimpleNamespace
        cli = Path(__file__).resolve().parents[2] / "build/Release/helix_agent_cli.exe"
        if not cli.exists():
            self.skipTest("Release worker unavailable")
        args = SimpleNamespace(cli=cli, model=self.root / "missing.bpk")
        with self.assertRaisesRegex(ValueError, "Worker failed"):
            await asyncio.wait_for(peer.worker(args, self.root, b"inspect"), 10)

    async def test_disconnect_cancel_revoke(self):
        for action in ("drop", "cancel", "revoke"):
            self.msg["id"] = str(uuid.uuid4())
            stopped = asyncio.Event()

            async def waiting(*args):
                try:
                    await asyncio.sleep(30)
                finally:
                    stopped.set()

            with patch.object(peer, "load", return_value=self.record) as read, \
                 patch.object(peer, "worker", waiting):
                async with self.request() as (task, c):
                    self.assertEqual((await c.recv())["status"], "accepted")
                    if action == "drop":
                        c.writer.close()
                        with self.assertRaises(asyncio.IncompleteReadError):
                            await task
                    elif action == "cancel":
                        await c.send(cancel=self.msg["id"])
                        self.assertEqual((await c.recv())["status"], "cancelled")
                        await task
                    else:
                        self.assertEqual((await c.recv())["status"], "running")
                        read.return_value = None
                        with self.assertRaises(PermissionError):
                            await task
                    self.assertTrue(stopped.is_set())


if __name__ == "__main__":
    unittest.main()
