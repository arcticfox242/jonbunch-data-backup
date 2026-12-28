# Jon Bunch Data Backup

A Windows (7, 8, 10, 11) data-backup utility for computer-repair technicians. It copies a customer's
Documents, Pictures, Downloads, Videos (plus optional Desktop, Music, browser bookmarks and email data)
to a dated folder (`YYYYMMDD`) on a USB drive or other disk, verifies the copy, and prints a customer
report. It can also back up from a customer's drive that is plugged in (a dead PC's disk), and restore.

Written in plain Win32 C with no C runtime, so it is one small, self-contained program.
Home: <https://support.jonbunch.com>

## Download
Get the installer or the portable program from the [Releases](../../releases) page.

## Build
Needs Python 3 and NSIS (for the installer). On Linux or Windows:

    pip install ziglang
    bash build.sh                        # -> JonBunch_Backup.exe
    cd installer && makensis JonBunch_Backup.nsi    # -> JonBunch_Backup_Setup.exe

## Privacy policy
This program does not collect, store or send any information about you or your customers to anyone.
It makes no network connections. Everything it reads is copied only to the destination folder you
choose on your own drive, and the customer report is saved next to that backup. Settings are kept in a
small `.ini` file in your own user profile (installed) or next to the program (portable).

## Code signing policy
Free code signing provided by [SignPath.io](https://signpath.io), certificate by
[SignPath Foundation](https://signpath.org).

- Signed releases are built by GitHub Actions from this public repository (see
  `.github/workflows/release.yml`) and submitted to SignPath from that workflow only.
- Roles:
  - Committers and reviewers: the repository owner (Jon Bunch) and any collaborators listed on GitHub.
  - Approvers: Jon Bunch.
- Multi-factor authentication is required on the GitHub and SignPath accounts used for releases.
- Only the files `JonBunch_Backup.exe` and `JonBunch_Backup_Setup.exe` built from this repository are signed.

## Branding
The name "Jon Bunch Computer Repair" and the logo in `assets/` identify the author's business. The code is
MIT-licensed; if you fork it, please replace the name and logo with your own.

## License
[MIT](LICENSE)
