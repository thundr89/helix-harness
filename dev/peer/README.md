# HELIX peer review on Windows

This optional command-line bridge runs separately from the desktop UI. It requires two Windows user credential stores and Python 3.11+. Run these commands from the repository root on each machine in a dedicated environment.

    python -m pip install -r dev/peer/requirements.txt
    python dev/peer/test_peer.py -v

## Pair once

On the machine with the local model, choose a dedicated project directory without secrets. Share only the intended interface on a trusted network. The default listener is loopback. Substitute the host LAN address below. No automatic discovery or firewall changes.

    python dev/peer/peer.py host D:\project --bind 192.168.1.7

On the requesting computer run

    python dev/peer/peer.py join 192.168.1.7

Compare the **entire** fingerprint over an independent channel, plus the names and read-only project scope. Names are self-reported. Both people must confirm by typing the final eight characters shown on the other screen. Only then enter the host PIN on the client. A mismatch means stop immediately. The invitation expires after 120 seconds, three connections or one successful PIN. Keep the printed pair ID. If interrupted after saving on only one machine, revoke there and pair again.

## Run reviews

On the model host run

    python dev/peer/peer.py serve PAIR_ID --bind 192.168.1.7 --cli build\Release\helix_agent_cli.exe --model D:\models\local.bpk

For an already loaded local LM Studio model, replace the model path with lmstudio:MODEL_ID. This always targets 127.0.0.1:1234 on the serving machine. No API key, remote URL or model selection is accepted from a peer. If there was no successful workspace tool result, the CLI rejects the review.

On the requester run

    python dev/peer/peer.py review PAIR_ID 192.168.1.7 "Inspect README.md for stale instructions"

Use --port on both sides to change TCP port 47831. Pass --id UUID to associate a request with an existing task. The host claims the ID before launching the worker. Reusing the ID in the same pairing reports duplicate even after a crash. Receipts under %LOCALAPPDATA%\HELIX\peer contain only IDs. Ctrl+C cancels the request. A disconnect stops the child. Progress is elapsed time, not token output. Treat the JSON result as untrusted. Command arguments can appear in local process listings and shell history.

To withdraw access, run this on the host. Also clear the client copy on the other device.

    python dev/peer/peer.py revoke PAIR_ID

## Scope and limits

The initial Noise NN connection requires manual handshake fingerprint authentication. The PIN is sent only after both confirmations. A random 32-byte pairing key is stored in Windows Credential Manager. Subsequent sessions use Noise NNpsk0 with the pair ID in the prologue. Trust is directional. The host fixes the canonical workspace path at pairing and chooses its own executable and model at startup. Revoke before replacing that directory. Access covers **all readable project contents**, including any credentials in the project. Local processes under your Windows account are trusted.

One request at a time, 16 KiB input, 48 KB worker answer, 135 seconds per serving session. The only execution path is HELIX --delegate with read_lines, list_dir and search_code, six steps and a 100-second agent budget. Nested delegation is unavailable. The listener must be started explicitly. No GUI or unattended service installation.

Seven Windows tests cover loopback pairing with simulated prompts, expiry, attempt limits, reuse, incorrect peer key, actual credential storage and removal, scope and hop rejection, persistent deduplication, cancellation, disconnect, revocation and CLI missing-model failure. Successful model output and long-running work use test doubles. The additional live_loopback.py test uses two TCP endpoints and separate in-memory pairing records for the same Windows account. Human confirmations are simulated. The native CLI reads a fresh random token from a temporary workspace. Example from the repository root

    python dev/peer/live_loopback.py llama-3.2-1b-instruct nvidia/nemotron-3-nano-4b qwen/qwen3.5-9b

The final local run passed with Nemotron 4B and Qwen 3.5 9B. Llama 3.2 1B failed to produce a verified answer. Individual generations can vary. Physical devices and manual confirmation remain **UNTESTED**.

References include the [Noise channel binding specification](https://noiseprotocol.org/noise.html#channel-binding) and [Windows Credential Manager](https://learn.microsoft.com/en-us/windows/win32/api/wincred/nf-wincred-credwritew).
