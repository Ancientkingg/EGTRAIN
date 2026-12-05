# Updating EGTRAIN

This page says how EGTRAIN checks for a newer release and how it installs one. [Installing EGTRAIN](install.md) describes the first install of each system.

## Checks and consent

On the first start, after the startup windows (Recover Unsaved Work if it appears, then Open a Case) have closed, EGTRAIN asks whether to check for releases automatically. You
can disable or re-enable automatic checks from **Help** or in [Settings](how-to.md#change-the-application-settings). **Check for Updates...**
always performs a manual check, even when automatic checks are disabled. An
available update is downloaded only after consent; **Update and Restart**
installs it and relaunches the application. If the install location is not
writable, download the release and install it with the platform's normal
permissions instead. On macOS, EGTRAIN cannot update itself while it runs from a
disk image or another read-only location; move it to the Applications folder
first.

EGTRAIN looks for a newer release in the list of releases on the [EGTRAIN website](https://egtrain.samuelbruin.com/) and downloads an update from `bin.samuelbruin.com`, where the website keeps the release files. Checks and downloads do not depend on the choices of [Privacy and diagnostics](privacy-and-diagnostics.md). The server of the website logs them as it logs every request; the [privacy page](https://egtrain.samuelbruin.com/privacy/) says what the log holds and how long it is kept. EGTRAIN 1.0.5 and earlier look for releases at their earlier address, where the first release that looks on the website is also published, so they update as before.

When a newer release exists, a message reads `EGTRAIN <new version> is available. You are using <your version>.` (on Windows and Linux its title is `EGTRAIN Update`) and shows the release notes with their line breaks and lists. Long notes end after the last whole paragraph or list item that fits, never inside a sentence or on a heading, and point to the release page, which is on the website: `https://egtrain.samuelbruin.com/releases/<version>/`. The buttons are **Update and Restart** (when this copy can update itself), **Open Release Page**, **Later** and **Stop Checking**.

Production updates are stable versioned releases. With automatic checks enabled,
EGTRAIN offers newer releases on the next application start; it does not interrupt
an already-running session when a release is published. Use **Help > Check for
Updates...** to check immediately. Installing an update always requires consent.

## Installed and portable Windows copies

EGTRAIN counts a Windows copy as managed by an installer when the file
`installed-by-setup.ini` is in the same folder as `QEGTRAIN.exe`. The EGTRAIN
installer writes that file and the portable package does not contain it. Such a
copy does not replace its own files. **Update and Restart** downloads the Setup
program of the newer release instead of the portable package, checks it against
the update manifest, closes EGTRAIN, runs the Setup without windows and starts
EGTRAIN again. A portable folder that holds the file, for example one zipped from
an installed copy, is treated the same way until the file is deleted.

EGTRAIN does not take the end of the Setup for a successful update. At the next
start it compares the version that the update was to install with the version
that runs. It tells you once that EGTRAIN was updated, that the Setup finished but
an older version runs, or that the Setup did not finish and the installation may
be incomplete. In the last case download the Setup from the release page and run
it again.

## What happens during an update

An update is prepared in a hidden `.qegtrain-update-*` folder next to the
installation, and the updated application starts in its own directory. After a
successful update the folder is removed. On Windows the update helper cannot
delete itself, so the application removes the rest about 20 seconds after it
started, or at its next start when it was closed before that. Folders left by an
interrupted update are removed at a start of the application once they are older
than an hour, and when the next update starts once nothing in them changed for five
minutes.

A copy that replaces its own files (the macOS app, the Linux AppImage and a
portable Windows copy) keeps the previous version next to the installation while
the new one starts, under the same name followed by `.egtrain-old`, so that the
update helper can put it back. At its start the new version tells you once
`EGTRAIN was updated to version <version>.`, as an installed Windows copy does
after the Setup. About 20 seconds after that start it removes the previous
version, or about 20 seconds after a later start when it was closed sooner. The
new version holds only the files of the release, so files that you added to the
folder of a portable copy are removed with the previous version. Close other
EGTRAIN windows of the same copy before you update: one that keeps running would
run from the removed version. EGTRAIN 1.0.4 and earlier keep the previous version
until the next update, and an update from one of those versions ends without the
message, because the version that is replaced runs the update.

When the new version cannot be started, the update helper puts the previous
version back, removes the staging folder and starts it again. That version then tells you once which version
could not be started. Automatic checks do not offer that version again, a newer
version is offered as usual, and **Help > Check for Updates...** still offers it.
If the helper cannot move the new version aside to do that, the new version stays
installed and the helper starts it once more.

The helper tries again for a few seconds when it cannot rename the installation,
because on Windows a file of the application that just ended can stay locked for a
short time. If the files still cannot be replaced, or EGTRAIN does not close within
five minutes after **Update and Restart**, the previous version stays
installed and starts again, and the helper removes the staging folder (on
Windows the helper itself stays until the next start removes it). That
version then tells you once that the update to the new version could not be
applied. Automatic checks keep offering it, and **Help > Check for Updates...**
tries again.

## Earlier builds

Production build 107 and earlier have no updater and need one manual upgrade.
The Linux AppImage from production build 111 also needs one manual upgrade to
correct its update-staging path. After that, use **Update and Restart** for
future releases. Windows and macOS build 111 can update in place.
