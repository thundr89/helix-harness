"""Local-only provider and cancellation tests with the native net_test executable."""
import json
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import subprocess
from threading import Thread


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        assert self.path == "/v1/chat/completions" and not self.headers.get("Authorization")
        assert body["stream"] and body["tools"][0]["function"]["name"] == "probe"
        self.server.requests += 1
        i = self.server.requests
        if i >= 5:
            self.send_error(401 if i == 5 else 429)
            return
        self.send_response(200)
        self.send_header("Content-Type","text/event-stream")
        self.end_headers()

        def event(delta, finish=None):
            data = {"choices":[{"delta":delta, "finish_reason":finish}]}
            self.wfile.write(("data: "+json.dumps(data)+"\r\n\r\n").encode())

        event({"content":"he"})
        if i == 3:
            return
        event({"content":"llo","tool_calls":[{"index":0,"id":"call","function":{"name":"probe","arguments":"{"}}]})
        if i == 4:
            self.wfile.write(b"data: broken\n\n")
            return
        event({"tool_calls":[{"index":0,"function":{"arguments":"}"}}]},"tool_calls")
        if i != 2:
            self.wfile.write(b"data: [DONE]\n\n")


with HTTPServer(("127.0.0.1",0),Handler) as server:
    server.requests = 0
    Thread(target=server.serve_forever,daemon=True).start()
    try:
        subprocess.run([Path("build/Release/net_test.exe").resolve(),"--mock",str(server.server_port)],
                       timeout=20,check=True)
        assert server.requests == 6
    finally:
        server.shutdown()
