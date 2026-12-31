# HELIX managed connectors

Run `python -I dev/connectors/install.py` from the trusted Candy checkout on Windows. The installer creates a separate Python environment and copies the reviewed worker under `%LOCALAPPDATA%\HelixUI\connectors`. Re-run after worker changes. Existing profiles are preserved. The installer detects Blender in Program Files. Network connections require manual profile creation. Remove a profile to disable it.

The agent receives only configured tool and profile names. Every operation requires approval. Review the destination, account, directory, action and arguments. These helpers run with your account permissions outside the AppContainer. A Windows Job Object stops the local worker and its children on cancellation or deadline. Disconnecting cannot roll back remote side effects. Peer and MCP workers cannot invoke these tools.

Example entries for profiles.json follow. Use unique short profile names. The file is local trusted configuration. Never put passwords, API keys or secrets in commands.

```json
{
  "blender": {
    "type": "blender", "executable": "C:/Program Files/Blender Foundation/Blender 5.2/blender.exe",
    "allow": ["version", "inspect", "preview"]
  },
  "studio": {
    "type": "comfyui", "url": "http://127.0.0.1:8188",
    "allow": ["discover", "validate", "submit", "status", "cancel", "collect"],
    "nodes": ["CheckpointLoaderSimple", "EmptyLatentImage", "CLIPTextEncode", "KSampler", "VAEDecode", "SaveImage"]
  },
  "review": {
    "type": "ssh", "host": "build.example.org", "port": 22, "user": "review",
    "root": "/srv/review", "allow": ["list", "download", "command"],
    "commands": {"revision": "git rev-parse HEAD"}
  },
  "share": {
    "type": "ftps", "host": "files.example.org", "user": "review", "root": "/share",
    "allow": ["list", "download"], "credential": "share"
  }
}
```

- SSH uses the local agent and the adjacent known_hosts file. Verify the host key independently before adding it. Only literal configured command aliases run. Commands start in the configured directory. Enforce server-side confinement with a restricted account. SFTP creation is exclusive.
- FTPS uses explicit TLS with certificate validation and protected data connections. Set a Windows generic credential named `HELIX/transfer/share` for the example. Plain FTP requires both type ftp and allow_plain set to true and displays a warning. Uploads require STOU support to avoid replacing files. Remote partial uploads can remain if a process or connection is terminated.
- Transfers use a single remote filename under the configured root. Local paths are workspace-relative. Downloads publish new files only. The size limit is 64 MiB.
- Blender runs in background with automatic script execution disabled. Open trusted files only. Preview needs a camera and produces a sibling .preview.png using Workbench. A disposable copy does not carry external linked assets.
- ComfyUI accepts an API-format graph up to 1 MiB and 128 nodes. Use validate first to review input fields, node availability and output types. Explicitly approve only trusted nodes and workflows. A node allowlist cannot sandbox node code. Uploading arbitrary assets is disabled. Collect accepts PNG output only. Cancel removes only a matching pending job submitted from this workspace and profile. It never interrupts unrelated active work.

Run `python dev/connectors/test_worker.py` with Paramiko installed and `python dev/connectors/test_ftp_local.py` with pyftpdlib for the optional local FTP test. For a trusted disposable Blender fixture named fixture.blend, run `build/Release/net_test.exe PATH_TO_FIXTURE_DIRECTORY` once. The test refuses an existing preview.
