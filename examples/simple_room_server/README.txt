E290 room cleanup — v1.18.0-e290-env-r2

Copy MyMesh.cpp, MyMesh.h and main.cpp into examples/simple_room_server/.
Keep your existing UITask.cpp and UITask.h. Do not add main.cpp alongside
another copy of the room main source; replace the existing main.cpp.

Restored:
- Display loop and scrolling through the existing UITask implementation.
- Automatic private environment message on successful login.
- Sensor polling and telemetry requests remain enabled.
- Environment values remain placeholders until a sensor is implemented.

Persistent CLI setting (USB CLI or authenticated admin remote CLI):
  get env.login
  set env.login on
  set env.login off
Default: on. Applies to subsequent logins without reboot. Disabling does not
cancel a message already queued for transmission. Does not disable telemetry
queries or the display environment header.
Stored separately in /room_env, with /room_env.bak recovery, without changing
upstream preferences or saved contact/name formats. Factory erase resets it.

Diagnostics added during troubleshooting are behind #ifdef DEBUG.
Enable with -D DEBUG in this environment's build_flags; omit it for normal use.
Existing upstream MESH_DEBUG/MESH_PACKET_LOGGING options remain independent.
Normal serial CLI output and optional packet-file logging are preserved.

Routing is unchanged from the uploaded files: first CLI reply is direct when
a route is known, otherwise flood; exact cached retries can be flooded.
This cleanup does NOT introduce forced flooding or fix unreliable direct paths.
Room-post ACK handling, name-cache persistence and CLI response caching remain.

Default version: v1.18.0-e290-env-r2; build date: __DATE__.
If platformio.ini defines FIRMWARE_VERSION or FIRMWARE_BUILD_DATE, those values
still override the header. Update/remove those overrides as appropriate.

Validation: extracted settings/CLI code compiled with g++ -std=c++11 and passed
host tests for defaults, get/set, persistence, invalid input, failed writes,
backup recovery and erased settings. Structural checks confirmed diagnostic
isolation and restored display/login/telemetry paths.
Full ESP32 firmware compilation and hardware testing were not performed.

Build:
  ~/.venvs/meshcore/bin/pio run -e Heltec_E290_room_server
