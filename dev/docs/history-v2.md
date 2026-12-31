# Conversation storage and recovery

Helix uses Windows SQLite. Each existing workspace history directory gets a history-v2 subdirectory. A GUID in workspace.id identifies the workspace record. Conversation folders use opaque IDs, independent of title or UI order. Each chat.sqlite is authoritative. The small index.sqlite contains workspace, conversation, title, last activity in UTC milliseconds and position. Helix rebuilds it from the conversation directories on load.

## Migration

First launch prepares a sibling staging directory and copies the original history into history.legacy. The legacy file stays untouched. A complete staged tree is published by a same-volume rename. Failed staging directories are ignored. Legacy messages had no IDs or timestamps. Alternating user and assistant roles are inferred once, timestamps are zero and the state is legacy_unknown. An incomplete final pair has an empty answer. Malformed lengths abort migration without replacing the original. Older Helix builds do not see new SQLite conversations.

## Recorded data

Turns and messages have stable GUIDs, explicit sequence, timestamps, role, state and question references. Tool calls, results and retries are separate events. The visible messages remain distinct from backend input frames. Each generation records the effective ordered system and user content, expanded skills, tool schemas, calls, results, reasoning fields present in the input, image bytes, local model parameters and sampling fields. The recorder uses an allowlist of inference settings. It does not collect authentication settings or the process environment.

A snapshot may contain private text, local file contents, paths or secrets present in the conversation itself. Files are local SQLite databases without application-level encryption. Repeated input frames and full snapshots can consume significant disk space. Treat exports as private.

## Shortening and recovery

Use the history icon next to Recent chats in the Agent sidebar with a conversation selected. Save a snapshot, inspect excerpts, export a full SQLite copy to a new permitted file or restore a separate conversation. The modal reports total snapshot disk usage. Copies are kept until explicitly removed or the conversation is deleted. Legacy backups remain separate.

Between turns, Helix checks the last request against 85% of the configured context. It also checks the previous Agent restore limit of 24 messages and 16 KiB. Before shortening, SQLite backup writes a temporary database. Integrity, references, attachment lengths and snapshot identity are checked before publication. Only then is the summary and its snapshot ID committed to the live chat. A failed write leaves the live cursor unchanged. The summary uses bounded excerpts from up to four recent pairs and part of the preceding summary. It is not a model-generated summary.

Branch restoration assigns a new chat ID and keeps the original turn and message IDs for provenance. It restores the stored pre-cut history without executing any commands. The normal context limits apply on subsequent requests. replayInput reconstructs an individual recorded backend input for inspection or testing. It does not restore GPU caches or guarantee the same generated response.

## Verification

Build helix_history_test in Release and run build/Release/helix_history_test.exe. An optional path to a legacy history file runs migration on a private temporary copy. The test never opens the supplied file for writing.
