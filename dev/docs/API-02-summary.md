# API-02 destination approval and credentials

The GUI asks for confirmation before a compatible-provider turn. It identifies the destination, model, prior messages, instructions, text attachments and possible project tool results. The approval covers subsequent model calls within that turn. Only approve a destination trusted with those contents.

For OpenAI-compatible HTTPS, set HELIX_CLOUD_ENDPOINT and HELIX_CLOUD_API_KEY in the process environment. For Azure v1 use HELIX_AZURE_ENDPOINT and HELIX_AZURE_API_KEY. The endpoint must exactly match the full configured completion URL. Do not put credentials in the URL or model identifier. Loopback HTTP sends no credentials. Existing process environment variables may be inherited by local child processes.

Requests are capped at 4 MiB, streamed responses at 8 MiB. No redirect or automatic request replay. A 429 starts a 30-second cooldown. Request headers, raw provider errors and credentials are omitted from backend diagnostics. Normal conversation storage still contains prompts and generated content. Test with python tests/cloud_mock.py after building net_test.
