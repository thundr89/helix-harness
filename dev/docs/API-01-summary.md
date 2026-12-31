# API-01 compatible provider

Select OpenAI compatible / LM Studio or Azure OpenAI v1 under Backends. Enter the explicit model or deployment ID and the full chat completions URL. Basalt remains the offline default. LM Studio accepts http://127.0.0.1:1234/v1/chat/completions without a key. For HTTPS use the [endpoint-bound credential settings](API-02-summary.md).

The native C++ adapter uses libcurl and nlohmann/json. It consumes streaming text and indexed tool call fragments. It rejects images, malformed responses, unfinished tool calls and missing stream termination. It does not discover models or provide a local tokenizer, reasoning channel or GPU telemetry.

The Windows build fetches pinned source archives under the build directory. Third-party notices ship beside the binary. The existing web tools retain WinHTTP pending RT-03.

Tested on local LM Studio and the HTTP fixture in tests/cloud_mock.py. Public cloud endpoints, Azure and Linux runtime behavior are UNTESTED.
