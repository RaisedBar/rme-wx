# NVDA Controller Client

`x64/nvdaControllerClient.dll` is NV Access's NVDA Controller Client API 3.0, unchanged, from
`https://download.nvaccess.org/releases/2026.3.2/nvda_2026.3.2_controllerClient.zip` (NVDA 2026.3.2),
downloaded on 11 December 2026. It is signed by NV Access Limited. SHA-256:
41160c1a1b2cf753d9fa51075eef9da0ca48415d59b1d0015affe5fcea42285c

It is licensed under the GNU Lesser General Public License 2.1 (`license.txt`). TotalMix Access does not
link to it: the DLL is a resource of the program, which writes it to a temporary file and loads it at run
time (`src/app/Announce_msw.cpp`), so that NVDA speaks the app's announcements while the app is in the
background.

To update it, download the newest `*_controllerClient.zip` from https://download.nvaccess.org/releases/stable/
and replace the DLL and `license.txt` with the ones from it.
