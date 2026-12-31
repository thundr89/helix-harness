"""Optional end-to-end loopback test. Requires pyftpdlib, never contacts a LAN host."""
from pathlib import Path
import tempfile
import threading
from unittest.mock import patch

from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer
import worker


def main():
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        share = root / "remote"
        share.mkdir()
        (share/"demo.txt").write_text("original")
        auth = DummyAuthorizer()
        auth.add_user("fixture","local",str(share),perm="elrw")
        FTPHandler.authorizer = auth
        server = FTPServer(("127.0.0.1",0),FTPHandler)
        thread = threading.Thread(target=server.serve_forever,kwargs={"timeout":0.1},daemon=True)
        thread.start()
        p = dict(type="ftp",allow_plain=True,host="127.0.0.1",port=server.socket.getsockname()[1],
                 root="/",user="fixture",allow=["list","download","upload"])
        with patch.object(worker,"password",return_value="local"):
            try:
                def run(action, **args):
                    return worker.run(root,dict(config=p,action=action,**args))
                assert "demo.txt" in run("list")
                run("download",item="demo.txt",path="copy.txt")
                assert (root/"copy.txt").read_text()=="original"
                (root/"copy.txt").write_text("new")
                run("upload",item="demo.txt",path="copy.txt")
                assert (share/"demo.txt").read_text()=="original"
                assert sorted(f.read_text() for f in share.iterdir()) == ["new","original"]
                print("PASS list, download, unique upload")
            finally:
                server.close_all()
                thread.join(2)


if __name__ == "__main__":
    main()
