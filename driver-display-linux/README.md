# Driver Display (Linux)

Install the `.swoftyaddon` in Swofty Launcher and enable **Driver Display (Linux)** in your F1 25 profile. Use one edition of Driver Display per profile. The in-game plugin loads with F1 25 under Proton.

Open the addon's settings to choose **Classic**, **Ferrari**, **McLaren**, or **Red Bull** and configure the page button, lap delta, shift lights, overtake side lights, tyre wear thresholds, Ferrari screen fix, and debug log. Screen selection and the Ferrari fix apply on the next launch. Enable UDP telemetry in F1 25 for full wheel data and bind the selected UDP Action to cycle pages.

Popups and alerts use the standard Driver Display defaults, including ERS mode changes off. This edition uses the built-in dashboards.

## Building

Run `python driver-display-linux/package.py` from the repository root on Windows with Visual Studio C++ Build Tools. It uses the sibling Driver Display sources and screen assets and writes `driver-display-linux/dist/sedz.driver-display-linux.swoftyaddon`.
