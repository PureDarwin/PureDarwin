// gradients.js - the desktop pictures' gradients, layers listed top first as in CSS backgrounds
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// render.html draws them in a browser, render.py renders the JPGs the build installs.
// The part between the outer braces is JSON.
PD_GRADIENTS = {
  "Sunset": [
    { "radial": [120, 90], "at": [18, 115], "stops": [["#f0b583", 0], ["#f0b583", 38], ["transparent", 38.3]] },
    { "radial": [80, 140], "at": [108, 40], "stops": [["#df6a6a", 0], ["#df6a6a", 46], ["transparent", 46.4]] },
    { "radial": [90, 60], "at": [70, 52], "stops": [["rgba(255,235,230,.55)", 0], ["rgba(255,235,230,.55)", 8], ["transparent", 30]] },
    { "linear": 135, "stops": [["#e08a5c", 0], ["#e79a6c", 40], ["#e2777a", 70], ["#d4504f", 100]] }
  ],
  "Lagoon": [
    { "radial": [120, 90], "at": [18, 115], "stops": [["#7fd3c9", 0], ["#7fd3c9", 38], ["transparent", 38.3]] },
    { "radial": [80, 140], "at": [108, 40], "stops": [["#3b6fd1", 0], ["#3b6fd1", 46], ["transparent", 46.4]] },
    { "linear": 135, "stops": [["#3fa7b5", 0], ["#4b9ad6", 50], ["#2f4fae", 100]] }
  ],
  "Dusk": [
    { "radial": [120, 90], "at": [18, 115], "stops": [["#c58ad8", 0], ["#c58ad8", 38], ["transparent", 38.3]] },
    { "radial": [80, 140], "at": [108, 40], "stops": [["#3a2a6b", 0], ["#3a2a6b", 46], ["transparent", 46.4]] },
    { "linear": 135, "stops": [["#8b5fbf", 0], ["#6a4aa8", 50], ["#2b1f55", 100]] }
  ],
  "Graphite": [
    { "radial": [120, 90], "at": [18, 115], "stops": [["#8d8f94", 0], ["#8d8f94", 38], ["transparent", 38.3]] },
    { "radial": [80, 140], "at": [108, 40], "stops": [["#2c2e33", 0], ["#2c2e33", 46], ["transparent", 46.4]] },
    { "linear": 135, "stops": [["#6c6f75", 0], ["#4a4d53", 50], ["#222428", 100]] }
  ]
};
