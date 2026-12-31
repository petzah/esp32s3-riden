#pragma once
// /llms.txt (https://llmstxt.org): tells an AI agent that was pointed at the web page how to use
// the dongle. The page itself is JavaScript and says nothing to an agent that only fetches it.
// No ESPHome dependencies: unit-tested on the host.

#include <cstdio>
#include <string>

#include "riden_api_v1.h"

namespace esphome {
namespace riden_web {

// Links are relative to the file, so they work at /llms.txt and /psu/llms.txt.
// What the owner set for the MCP server (read-only, limits) is stated for the REST API too: the
// API doesn't enforce it, and this file must not show agents a way around it.
// Limits also count while MCP is off: they are the owner's word on what AI agents may do.
inline std::string render_llms_txt(const McpConfig &mcp, bool rest_api = true) {
  const bool read_only = mcp.read_only;
  std::string t;
  t.reserve(4096);
  t += "# Riden PSU dongle\n\n"
       "> WiFi dongle in a Riden RD60xx/RK60xx bench power supply (PSU). It reads and controls the real "
       "output voltage and current";
  t += mcp.enabled && rest_api ? ", over MCP or a JSON REST API on this host.\n\n"
       : mcp.enabled           ? ", over MCP on this host.\n\n"
       : rest_api              ? ", over a JSON REST API on this host.\n\n"
                               : ".\n\n";
  if (!mcp.enabled && !rest_api) {
    t += "The owner has turned off both interfaces for AI agents and scripts, MCP and the REST API. Don't use the web "
         "page's own `/api/...` instead. If the user wants you to use the dongle, ask them to turn one on: on the "
         "page, Dongle tab, \"REST API and MCP\".\n";
    return t;
  }
  t +=
       "The web page here is a JavaScript app for people. Don't parse it or call its own `/api/state`, "
       "`/api/set`, ... (they change without notice): use the interfaces below.\n\n"
       "### Safety\n\n"
       "- This is real hardware: a wrong voltage or current can destroy what is connected, or start a fire.\n";
  if (read_only) {
    t += "- **The owner allows AI agents to read only.**";
    t += rest_api ? " The MCP server enforces it; the REST API doesn't, so send it GET requests only, never POST.\n" : "\n";
  } else {
    t += "- Agree the voltage and current limit with the user before you switch the output on, or change them "
         "while it is on. Don't guess values.\n"
         "- Read the status first: the output may already be on, with something connected.\n"
         "- After a change, read the status again to check it. Writes are queued and take effect within "
         "about a second.\n";
    char line[160];
    const char *also = rest_api ? " Keep to it with the REST API too." : "";
    if (mcp.max_voltage > 0) {
      std::snprintf(line, sizeof(line), "- The owner's limit for AI agents: at most %.2f V.%s\n", mcp.max_voltage, also);
      t += line;
    }
    if (mcp.max_current > 0) {
      std::snprintf(line, sizeof(line), "- The owner's limit for AI agents: at most %.2f A.%s\n", mcp.max_current, also);
      t += line;
    }
  }
  t += "- Status 401 means the dongle has a login (HTTP Basic, user name usually `admin`): ask the user for it.\n\n";

  if (mcp.enabled) {
    t += "### MCP server (preferred)\n\n"
         "Streamable HTTP at `/mcp` on this host (POST only; a GET answers 405). If you can't add MCP servers "
         "yourself, ask the user to, for example in Claude Code:\n\n"
         "```\nclaude mcp add --transport http riden http://<this host>/mcp\n```\n\n";
    t += read_only ? "Tools: get_status, list_presets, get_history.\n\n"
                   : "Tools: get_status, set_output, set_protection, list_presets, save_preset, recall_preset, "
                     "get_history, set_remote_control.\n\n";
  }

  static const char *const DOCUMENTATION =
      "## Documentation\n\n"
      "On GitHub, needs internet access.\n\n"
      "- [REST API and MCP](https://raw.githubusercontent.com/petzah/esp32s3-riden/main/docs/api.md): full reference with "
      "examples\n"
      "- [OpenAPI schema](https://raw.githubusercontent.com/petzah/esp32s3-riden/main/docs/openapi.yaml): REST API v1\n"
      "- [Using the dongle](https://raw.githubusercontent.com/petzah/esp32s3-riden/main/docs/usage.md): keypad lock, presets, "
      "Home Assistant\n";
  if (!rest_api) {
    t += "The owner has turned off the REST API.\n\n";
    return t + DOCUMENTATION;
  }

  t += "### REST API v1\n\n"
       "JSON in V, A, W, Ah, Wh and degrees C. `null`: not read yet.\n\n";
  if (!read_only) {
    t += "```\n"
         "POST api/v1/output            {\"voltage\":5,\"current\":0.5,\"enabled\":true}   any of voltage, current, ovp, ocp, enabled\n"
         "POST api/v1/presets/3         {\"voltage\":3.3,\"current\":0.2,\"ovp\":4,\"ocp\":0.3}   store preset 1-9, all fields\n"
         "POST api/v1/presets/3/recall  make preset 3 active (0: back to the manual setting M0)\n"
         "POST api/v1/remote            {\"enabled\":true}   take over the PSU; false releases its keypad\n"
         "```\n\n"
         "- Send `Content-Type: application/json`. `202` means queued, not applied yet.\n"
         "- One request sets voltage, current and limits before it switches the output.\n"
         "- `409`: the PSU can't be reached, or `remote_control` is false. Someone may be using its keypad then: "
         "ask before you take over.\n";
  }
  t += "- While `remote_control` is false the dongle doesn't talk to the PSU: readings are old.\n"
       "- Errors: `{\"ok\":false,\"error\":\"...\"}` says what is wrong.\n\n"
       "## Live data\n\n"
       "- [Status](api/v1/status): measurements, setpoints, output state, protection\n"
       "- [Info](api/v1/info): model, accepted ranges (`limits`), firmware version, MCP settings\n"
       "- [Presets](api/v1/presets): M1-M9, and M0 (slot 0, the manual setting)\n"
       "- [PSU settings](api/v1/settings): buzzer, backlight, ...\n"
       "- [History](api/v1/history?limit=100): recent samples, paged with `after` and `limit`\n"
       "- [Endpoints](api/v1/): list of all endpoints\n\n";
  return t + DOCUMENTATION;
}

}  // namespace riden_web
}  // namespace esphome
