# MT-07 GVRET bridge

This ESP-IDF application exposes the board's Classic CAN interface to
SavvyCAN over native USB serial or Wi-Fi TCP. It defaults to listen-only
capture at 500 kbps. Use active mode only on an isolated bench bus.

Use the [GVRET bridge wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/GVRET-Bridge)
for build and connection steps and the
[protocol reference](https://github.com/alth0/mt07-esp32s3-telmod/wiki/GVRET-Protocol)
for the command and frame formats.

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the API reference.
