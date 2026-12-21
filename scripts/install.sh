#!/usr/bin/env bash
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
ROOT="${HOME}/.local/share/mcp-server"
mkdir -p "${ROOT}/bin" "${ROOT}/config" "${ROOT}/state" "${ROOT}/logs"

make -C "${REPO}" release
install -m 755 "${REPO}/bin/mcpd" "${ROOT}/bin/mcpd"
install -m 755 "${REPO}/scripts/mcp-server" "${ROOT}/mcp-server"

# Keep user state intact; only create first-run files.
if [[ ! -f "${ROOT}/config/secrets.json" ]]; then
  python3 - "${ROOT}/config/secrets.json" <<'PY'
import json, secrets, sys
p = sys.argv[1]
data = {
    "oauthOwnerCode": secrets.token_urlsafe(24),
    "oauthSigningSecret": secrets.token_urlsafe(48),
    "localBearerToken": secrets.token_urlsafe(32),
}
with open(p, "x", encoding="utf-8") as f:
    json.dump(data, f, indent=2)
    f.write("\n")
PY
  chmod 600 "${ROOT}/config/secrets.json"
fi

if [[ ! -f "${ROOT}/config/config.json" ]]; then
  python3 - "${ROOT}/config/config.json" "${ROOT}/state/mcp.sqlite3" "$HOME" <<'PY'
import json, pathlib, sys
p, db, home = sys.argv[1:]
config = {
  "listenHost": "127.0.0.1", "listenPort": 8790,
  "publicOrigin": "http://127.0.0.1:8790", "stateDb": db,
  "modernProtocolEnabled": True, "builtinsVisibility": "all",
  "toolExposure": {"defaultProfile": "compact", "compactEnabled": True},
  "localListener": {"enabled": True, "listenHost": "127.0.0.1", "listenPort": 8791,
                     "authMode": "static_token", "defaultProfile": "compact", "includePublicTools": True},
  "allowedOrigins": ["https://chatgpt.com", "https://chat.openai.com", "https://gemini.google.com"],
  "projects": [{"id": "home", "path": home, "description": "Home files", "allowWrite": True, "trustedExecution": False}],
  "workspaceRoots": [{"path": home, "allowRead": True, "allowWrite": True}],
  "executableAliases": {"python3": "/usr/bin/python3", "bash": "/bin/bash", "git": "/usr/bin/git"}
}
with open(p, "x", encoding="utf-8") as f:
    json.dump(config, f, indent=2)
    f.write("\n")
PY
  chmod 600 "${ROOT}/config/config.json"
fi

"${ROOT}/mcp-server" start
printf 'Installed mcpd. Local MCP: http://127.0.0.1:8791/mcp\n'
