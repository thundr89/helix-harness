import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch, MagicMock
import uuid

import worker


class ConnectorTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.profile = {"type":"comfyui","url":"http://127.0.0.1:8188","nodes":["SaveImage"],
                        "allow":["validate","submit","cancel","status","collect"]}
        self.job = str(uuid.uuid4())
        self.routes = {"/object_info":{"SaveImage":{"input":{"required":{"images":{}}}}},
                       "/prompt":{"prompt_id":self.job},"/queue":{"queue_pending":[]}}
        self.calls = []
        self.file = self.root / "graph.json"
        self.file.write_text(json.dumps({"1":{"class_type":"SaveImage","inputs":{"images":"fixture"}}}))
        where = patch.object(worker,"__file__",str(self.root / "worker.py"))
        where.start()
        self.addCleanup(where.stop)
        opener = patch.object(worker.urllib.request,"build_opener")
        opener.start().return_value.open.side_effect = self.api
        self.addCleanup(opener.stop)

    def api(self,req,timeout):
        self.calls.append((req.selector,req.data))
        response = MagicMock()
        response.__enter__.return_value.read.return_value = json.dumps(self.routes[req.selector]).encode()
        return response

    def request(self,action,**kw):
        return worker.run(self.root,dict(config=self.profile,profile="local",action=action,**kw))

    def test_submit_status_scoped_cancel(self):
        self.assertEqual(self.request("submit",path="graph.json"),self.job)
        self.routes["/history/"+self.job] = {self.job:{"outputs":{},"status":{"status_str":"success"}}}
        self.assertEqual(self.request("status",item=self.job)["status"],"success")
        with self.assertRaises(FileNotFoundError):
            self.request("cancel",item=str(uuid.uuid4()))
        with self.assertRaises(PermissionError):
            self.request("cancel",item=self.job)
        self.routes["/queue"]["queue_pending"] = [[0,self.job]]
        self.request("cancel",item=self.job)
        self.assertEqual(json.loads(self.calls[-1][1]),{"delete":[self.job]})

    def test_missing_node_and_unapproved_upload(self):
        self.routes["/object_info"] = {}
        with self.assertRaises(PermissionError):
            self.request("submit",path="graph.json")
        with self.assertRaises(PermissionError):
            self.request("upload",path="graph.json")
        self.assertEqual(self.calls,[("/object_info",None)])

    def test_transfer_boundaries(self):
        for name in ("../escape","a/b","a\\b","name\nCOMMAND","C:x"):
            with self.assertRaises(PermissionError):
                worker.leaf(name)
        with self.assertRaises(FileExistsError):
            worker.publish(self.file,b"overwritten")
        self.assertNotEqual(self.file.read_bytes(),b"overwritten")
        with self.assertRaises(PermissionError):
            worker.ftp(self.root,{"type":"ftp"},{})

    def test_ftp_interrupted(self):
        p = {"type":"ftps","host":"test.invalid","user":"demo","root":"/share"}
        def interrupt(cmd,callback):
            callback(b"partial")
            raise TimeoutError
        with patch.object(worker,"password",return_value="test"),patch.object(worker.ftplib,"FTP_TLS") as tls:
            tls.return_value.retrbinary.side_effect = interrupt
            with self.assertRaises(TimeoutError):
                worker.ftp(self.root,p,{"action":"download","path":"out.txt","item":"remote"})
            tls.return_value.prot_p.assert_called_once()
            self.assertTrue(tls.call_args.kwargs["context"].check_hostname)
            self.assertFalse((self.root/"out.txt").exists())

    def test_ssh_unknown_host(self):
        import paramiko
        with patch.object(paramiko,"SSHClient") as ctor:
            client = ctor.return_value.__enter__.return_value
            client.connect.side_effect = paramiko.SSHException("host key rejected")
            with self.assertRaises(paramiko.SSHException):
                worker.ssh(self.root,{"host":"test.invalid","user":"test"},{"action":"list"})
            self.assertIsInstance(client.set_missing_host_key_policy.call_args.args[0],paramiko.RejectPolicy)
            client.open_sftp.assert_not_called()


if __name__ == "__main__":
    unittest.main()
