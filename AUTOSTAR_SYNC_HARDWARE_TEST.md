# Hardware test: LX200 Autostar sync read-back (indilib/indi#2578)

Temporary file on branch `claude/brave-babbage-e7rzdg`. It is removed before a pull request is opened.

This file is written for a Claude Code session running on the maintainer's own machine, the one the Autostar is
plugged into, and for the maintainer working with it. Read `AGENTS.md` first; this test is the hardware test of its
§5.3.

## What is being tested

Commit `7269db4` ("LX200 Autostar: fail a sync that the mount ignored") changes `LX200Autostar::Sync()`
(`drivers/telescope/lx200autostar.cpp`). After `:Sr`, `:Sd` and `:CM#` the driver now reads the position back with
`:GR#` and `:GD#`. If the mount is more than 0.1° from the target, the sync fails. Before this change, an unaligned
Autostar ignored `:CM#` but the driver logged "Synchronization successful." and published the target as the position.
`LX200GPS` (LX200 GPS, LX90, ETX) and OpenAstroTech are unchanged. The driver version is now 2.3.

The automated test `test/drivers/test_lx200_autostar.cpp` assumes one reply without evidence: that an **unaligned**
Autostar answers `:CM#` with the usual static string `" M31 EX GAL MAG 3.5 SZ178.0'#"`. The log from this test should
settle that.

## Hardware

Meade DS-2114 with Autostar 497, firmware 43Eg (to be confirmed), Meade 505 cable with an FTDI USB-serial adapter.
INDI 1.9.9 is installed system-wide and must stay untouched.

## Division of work

Per `AGENTS.md` rules 7 and 8, the agent does not operate the telescope and does not claim a hardware result on its
own:

- **The agent** builds the driver, starts a private `indiserver`, finds the log and writes the report.
- **The human** stops anything using the serial port, powers and aligns the mount, connects the driver and sends
  the syncs from a client (e.g. KStars), and says what the client and the handset showed.

If the human explicitly tells the agent to send a step itself (e.g. with `indi_setprop`), it may, and the report must
say who did each step.

## Steps for the agent

1. Clone or update the branch, outside any existing INDI checkout the maintainer's IDE uses:

   ```bash
   git clone -b claude/brave-babbage-e7rzdg https://github.com/c4tachan/indi.git indi-autostar
   ```

   If it already exists: `git -C indi-autostar pull`. Check that `git -C indi-autostar log --oneline -3` contains
   `7269db4` (or a later commit on this branch).

2. Build only the driver, in its own tree, with a job count below the number of cores (on a Raspberry Pi Zero 2 W
   use `-j1`: it has 512 MB of RAM). Do not install it; the system INDI must stay as it is.

   ```bash
   cd indi-autostar && cmake -B build -DCMAKE_BUILD_TYPE=Debug && make -C build -j1 indi_lx200generic
   ```

   If CMake stops on a missing library, tell the human which package is needed instead of installing system packages
   yourself (rule 7).

3. The executable picks the driver by the name it is started under, so add the Autostar name:

   ```bash
   ln -sf indi_lx200generic build/drivers/telescope/indi_lx200autostar
   ```

4. Ask the human to stop anything that holds the serial port (BorkedSight, a running `indiserver`), and wait until
   they confirm. Do not stop those programs yourself.

5. Start a private server: a port other than 7624, a throwaway configuration and a temporary HOME, so logs and park
   data stay out of the real `~/.indi`. Run it in the background and keep its output:

   ```bash
   mkdir -p /tmp/autostar-home && HOME=/tmp/autostar-home INDICONFIG=/tmp/autostar-home/config.xml indiserver -v -p 7625 $PWD/build/drivers/telescope/indi_lx200autostar 2> /tmp/autostar-home/indiserver.log
   ```

6. Tell the human to do the steps below and wait for their report after each one.

7. Collect the driver log from `/tmp/autostar-home/.indi/logs/` (one folder per date, then `indi_lx200autostar/`),
   find the `:CM#` exchanges and the `:GR#`/`:GD#` read-back after each, and write the report (see the end of this
   file). Stop the private `indiserver` you started, by its process id, when the human is done.

## Steps for the human

In a client connected to `localhost:7625`, device "LX200 Autostar":

1. **Logging.** Options tab: Debug → Enable; in Debug Levels and in Logging Levels tick "Scope Verbose"; Log Output
   → "To Log File".
2. **Connect.** Connection tab: set the port (e.g. `/dev/ttyUSB0`), then Connect. Nothing should move at connect.
3. **Not aligned.** With the handset powered on and alignment skipped, sync (Main Control: On Set → Sync, then set
   RA/DEC) to any coordinates. Expected: the error "Synchronization failed: the mount reports RA … DEC … instead of
   RA … DEC …", the coordinates turn red (alert), and the shown position stays what the mount reports (RA 0, DEC 0
   on 43Eg). Nothing moves.
4. **Aligned.** Do the usual alignment on the handset, then sync on a nearby star. Expected: "Synchronization
   successful.", and the client's RA/DEC match the handset's display. Nothing moves.
5. **Reconnect.** Disconnect, connect again, sync once more: the driver still answers.
6. Tell the agent what the client and the handset showed at each step, the firmware version (handset: Setup →
   Statistics, or the driver's "Firmware data" tab), the machine and OS used.

## Report

The agent writes `/tmp/autostar-home/report.md` (and shows it to the human) with:

- Device: model, Autostar model, **firmware version**, connection (505 cable + FTDI, USB).
- Host: OS and architecture; the INDI commit built (`git -C indi-autostar rev-parse HEAD`).
- Per step: what was done, by whom, what the client and the handset showed.
- From the log: the exact reply to `:CM#` when not aligned and when aligned, and the `:GR#`/`:GD#` replies after
  each sync. Say whether the unaligned reply matches the assumed `" M31 EX GAL MAG 3.5 SZ178.0'#"`.
- What was not tested (e.g. "not under a real sky", "only USB-serial").

The human brings the report and the log back to the cloud session that wrote the fix, which records them for the
pull request and updates the fake device in `test/drivers/test_lx200_autostar.cpp` if the real `:CM#` reply differs.
