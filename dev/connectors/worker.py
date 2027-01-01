"""Opt-in connector worker, called by the native approval broker only."""
from contextlib import closing
import ftplib
from itertools import islice
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import ssl
import stat
import subprocess
import sys
import tempfile
import urllib.parse
import uuid

LIMIT = 64 * 1024 * 1024


def require(condition):
    if not condition:
        raise PermissionError("Rejected connector request")


def leaf(name):
    require(isinstance(name, str) and re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.-]{0,150}", name)
            and not name.endswith(".") and not PurePosixPath(name).is_absolute())
    return name


def project(root, name, new=False):
    require(isinstance(name, str) and name and ":" not in name)
    parts = name.replace("\\", "/").split("/")
    require(all(p not in ("", ".", "..") and not p.endswith((" ", ".")) for p in parts))
    p = root
    for part in parts:
        p = p / part
        require(not p.is_symlink() and (not p.exists() or not
                (getattr(p.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)))
    require(p.resolve().is_relative_to(root) and p.parent.is_dir())
    if new:
        require(not p.exists() and p.suffix.lower() not in
                (".exe", ".dll", ".bat", ".ps1", ".cmd", ".com", ".lnk", ".scr", ".msi"))
    else:
        require(p.is_file() and p.stat().st_nlink == 1 and p.stat().st_size <= LIMIT)
    return p


def bounded(reader, limit=LIMIT):
    result = reader.read(limit+1)
    require(len(result) <= limit)
    return result


def publish(dest, data):
    require(len(data) <= LIMIT)
    with tempfile.NamedTemporaryFile(dir=dest.parent, delete=False) as f:
        tmp = Path(f.name)
        try:
            f.write(data)
        except BaseException:
            f.close()
            tmp.unlink(missing_ok=True)
            raise
    try:
        os.link(tmp, dest)  # Atomic no-clobber publication, including concurrent creates.
    finally:
        tmp.unlink(missing_ok=True)
    return dest.name


def remote_path(config):
    root = config["root"]
    require(root.startswith("/") and not root.startswith("//"))
    for part in PurePosixPath(root).parts[1:]:
        leaf(part)
    return root


def password(config):
    import win32cred
    ref = "HELIX/transfer/" + leaf(config["credential"])
    return win32cred.CredRead(ref, win32cred.CRED_TYPE_GENERIC, 0)["CredentialBlob"].decode("utf-16-le")


def ssh(root, p, a):
    import paramiko
    with paramiko.SSHClient() as client:
        client.load_host_keys(str(Path(__file__).parent / "known_hosts"))
        client.set_missing_host_key_policy(paramiko.RejectPolicy())
        client.connect(p["host"], port=p.get("port", 22), username=p["user"], look_for_keys=False,
                       allow_agent=True, timeout=10, auth_timeout=10, banner_timeout=10)
        action = a["action"]
        folder = remote_path(p)
        if action == "command":
            import shlex
            command = p["commands"][leaf(a["item"])]
            require(isinstance(command, str) and command)
            # Only literal administrator-defined commands. No model interpolation.
            stdin, stdout, stderr = client.exec_command("cd " + shlex.quote(folder) + " && " + command,
                                                        timeout=25)
            stdin.close()
            output = bounded(stdout, 8192)
            require(stdout.channel.recv_exit_status() == 0)
            return output.decode("utf8", "replace")
        with client.open_sftp() as sftp:
            sftp.get_channel().settimeout(20)
            sftp.chdir(folder)
            require(sftp.normalize(".") == str(PurePosixPath(folder)))
            if action == "list":
                return [entry.filename for entry in islice(sftp.listdir_iter("."),100)]
            name = leaf(a["item"])
            if action == "download":
                dest = project(root, a["path"], True)
                require(stat.S_ISREG(sftp.lstat(name).st_mode))
                with sftp.open(name, "rb") as f:
                    return publish(dest, bounded(f))
            require(action == "upload")
            data = project(root, a["path"]).read_bytes()
            handle = sftp.open(name, "wx")
            try:
                with handle:
                    handle.write(data)
            except BaseException:
                sftp.remove(name)
                raise
            return name


def ftp(root, p, a):
    plain = p["type"] == "ftp"
    require(not plain or p.get("allow_plain") is True)
    client = ftplib.FTP() if plain else ftplib.FTP_TLS(context=ssl.create_default_context())
    with closing(client):
        client.connect(p["host"], p.get("port", 21), timeout=15)
        client.login(p["user"], password(p))
        if not plain:
            client.prot_p()
        client.cwd(remote_path(p))
        action = a["action"]
        if action == "list":
            return client.nlst()[:100]
        name = leaf(a["item"])
        if action == "download":
            dest = project(root, a["path"], True)
            data = bytearray()

            def append(chunk):
                require(len(data)+len(chunk) <= LIMIT)
                data.extend(chunk)

            client.retrbinary("RETR " + name, append)
            return publish(dest, data)
        require(action == "upload")
        path = project(root, a["path"])
        # Never issue STOR against a caller-supplied filename. The server
        # must support RFC 959 unique storage and report the assigned name.
        with path.open("rb") as f:
            return client.storbinary("STOU " + name, f)


def blender(root, p, a):
    exe = Path(p["executable"])
    require(exe.is_absolute() and exe.is_file() and not exe.resolve().is_relative_to(root))
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        env = {k:v for k,v in os.environ.items() if not k.upper().startswith(("HELIX_", "PYTHON", "BLENDER_"))}
        env["BLENDER_USER_RESOURCES"] = folder
        if a["action"] == "version":
            return subprocess.check_output([exe, "--version"], cwd=folder, env=env, timeout=10).decode().splitlines()[0]
        source = project(root, a["path"])
        require(source.suffix.lower() == ".blend" and a["action"] in ("inspect", "preview"))
        shutil.copyfile(source, tmp / "source.blend")
        if a["action"] == "preview":
            dest = project(root, source.with_suffix(".preview.png").relative_to(root).as_posix(), True)
        subprocess.run([exe, "--background", "--factory-startup", "--disable-autoexec", "--offline-mode",
                        tmp / "source.blend", "--python-exit-code", "1", "--python",
                        Path(__file__).with_name("scene.py"), "--", a["action"]], cwd=folder, env=env,
                       stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       check=True, timeout=100)
        if a["action"] == "preview":
            with (tmp / "preview.png").open("rb") as f:
                publish(dest, bounded(f))
            return dest.relative_to(root).as_posix()
        return json.loads((tmp/"scene.json").read_text(encoding="utf8"))


def curl_request(url, payload, limit):
    import pycurl
    data = bytearray()

    def write(chunk):
        if len(data) + len(chunk) > limit:
            return 0
        data.extend(chunk)
        return len(chunk)

    with closing(pycurl.Curl()) as client:
        client.setopt(pycurl.URL, url)
        client.setopt(pycurl.PROXY, "")
        client.setopt(pycurl.FOLLOWLOCATION, 0)
        client.setopt(pycurl.SSL_VERIFYPEER, 1)
        client.setopt(pycurl.SSL_VERIFYHOST, 2)
        client.setopt(pycurl.TIMEOUT, 15)
        client.setopt(pycurl.HTTPHEADER, ["Content-Type: application/json"])
        client.setopt(pycurl.WRITEFUNCTION, write)
        if payload is not None:
            client.setopt(pycurl.POSTFIELDS, payload)
        client.perform()
        require(200 <= client.getinfo(pycurl.RESPONSE_CODE) < 300)
    return bytes(data)


def comfy(root, p, a):
    base = p["url"].rstrip("/")
    require(re.fullmatch(r"http://127\.0\.0\.1:[0-9]+|https://[a-zA-Z0-9.-]+(:[0-9]+)?", base))

    def api(route, body=None, raw=False):
        payload = None if body is None else json.dumps(body).encode()
        data = curl_request(base + route, payload, LIMIT if raw else 16*1024*1024)
        return data if raw else json.loads(data)

    action = a["action"]
    if action == "discover":
        nodes = api("/object_info")
        return {"available":sorted(set(p["nodes"]).intersection(nodes)),
                "models":api("/models/checkpoints")[:100]}
    registry = Path(__file__).parent / "jobs"
    registry.mkdir(exist_ok=True)
    if action in ("validate","submit"):
        path = project(root,a["path"])
        require(path.suffix.lower()==".json" and path.stat().st_size <= 1024*1024)
        graph = json.loads(path.read_bytes())
        require(isinstance(graph,dict) and 0 < len(graph) <= 128)
        nodes = api("/object_info")
        for key,node in graph.items():
            name = node["class_type"]
            require(key.isdecimal() and name in p["nodes"] and name in nodes)
            spec = nodes[name]["input"]
            inputs = node["inputs"]
            require(isinstance(inputs,dict) and set(spec.get("required",{})) <= inputs.keys())
            for field,value in inputs.items():
                require(field in spec.get("required",{}) or field in spec.get("optional",{}))
                if isinstance(value,list):
                    require(len(value)==2 and value[0] in graph and type(value[1]) is int and value[1]>=0)
                elif isinstance(value,str):
                    require(".." not in value and "://" not in value and not value.startswith(("/", "\\")) and ":" not in value)
                else:
                    require(type(value) in (int,float,bool))
        if action=="validate":
            return [{"id":k,"node":v["class_type"],"inputs":list(v["inputs"]),
                     "outputs":nodes[v["class_type"]].get("output",[])} for k,v in graph.items()]
        result = api("/prompt", {"prompt":graph})
        job = str(uuid.UUID(result["prompt_id"]))
        with (registry/job).open("x",encoding="utf8") as f:
            json.dump([base,str(root),a["profile"]],f)
        return job
    job = str(uuid.UUID(a["item"]))
    require(json.loads((registry/job).read_text(encoding="utf8")) == [base,str(root),a["profile"]])
    if action == "cancel":
        queue = api("/queue")
        require(any(row[1]==job for row in queue["queue_pending"]))
        api("/queue", {"delete":[job]},raw=True)
        return "Queue removal requested for " + job
    history = api("/history/"+job)
    if job not in history:
        require(action=="status")
        return "No completed job record"
    entry = history[job]
    images = [image for out in entry["outputs"].values() for image in out.get("images",[])]
    if action == "status":
        return {"status":entry["status"].get("status_str"),"images":len(images)}
    require(action == "collect")
    dest = project(root, a["path"], True)
    require(dest.suffix.lower()==".png")
    image = images[a.get("index",0)]
    require(image["type"]=="output")
    sub = image.get("subfolder","")
    if sub:
        for part in sub.split("/"):
            leaf(part)
    query = urllib.parse.urlencode(dict(filename=leaf(image["filename"]),subfolder=sub,type="output"))
    data = api("/view?"+query,raw=True)
    require(data.startswith(b"\x89PNG\r\n\x1a\n"))
    return publish(dest,data)


def run(root, args):
    p = args["config"]
    require(args["action"] in p["allow"] and root.is_dir())
    return {"blender":blender,"comfyui":comfy,"ssh":ssh,"ftps":ftp,"ftp":ftp}[p["type"]](root,p,args)


if __name__ == "__main__":
    try:
        result = run(Path(sys.argv[1]).resolve(strict=True),json.loads(sys.argv[2]))
        value = result if isinstance(result,str) else json.dumps(result,ensure_ascii=False)
        print(json.dumps({"ok":True,"result":value[:6000]},ensure_ascii=False))
    except Exception as exc:
        # Remote responses and exception messages may contain credentials.
        print(json.dumps({"ok":False,"result":"Operation failed or denied ("+type(exc).__name__+")"}))
