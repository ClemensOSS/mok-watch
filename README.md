# MOK Watch

MOK Watch checks selected Machine Owner Key (MOK) certificates when Debian boots.
If a firmware update clears a certificate, the optional recovery service can queue
it for enrollment and reboot once. Confirm the request locally in MokManager.

[Download the latest release](https://github.com/ClemensOSS/mok-watch/releases/latest) · [Setup](#setup-on-debian) · [Recovery and trust](#recovery-and-trust)

![Status in dark mode showing Secure Boot, recovery settings and two enrolled certificates](docs/screenshots/status.png)

| Settings | History |
| --- | --- |
| [![Settings in light mode with certificate selection, recovery controls and password verification](docs/screenshots/settings.png)](docs/screenshots/settings.png) | [![History of a firmware update and the resulting enrollment requests and confirmations](docs/screenshots/history.png)](docs/screenshots/history.png) |

*Screenshots use demo certificates and sample enrollment history. Select an image to enlarge it.*

## Setup on Debian

Download the amd64 package for your Debian suite from [GitHub Releases](https://github.com/ClemensOSS/mok-watch/releases/latest).

| Debian suite | Version 0.1.5 |
| --- | --- |
| Debian 13 (trixie) | [mok-watch_0.1.5_amd64.deb](https://github.com/ClemensOSS/mok-watch/releases/download/v0.1.5/mok-watch_0.1.5_amd64.deb) |
| Debian unstable (sid) | [mok-watch_0.1.5_sid_amd64.deb](https://github.com/ClemensOSS/mok-watch/releases/download/v0.1.5/mok-watch_0.1.5_sid_amd64.deb) |

Run the following from the download directory, substituting the sid filename on unstable.

```sh
sudo apt install ./mok-watch_0.1.5_amd64.deb
mok-watch
```

The **Status** tab shows system state, saved recovery settings, the last check and certificate status. In **Settings**, choose **System**, **Light** or **Dark** under **Appearance**. System follows the desktop portal’s color preference and falls back to Qt when unavailable. Apply saves the theme for your user account. Changing only the theme requires no administrator authentication.

1. In **Settings**, open **Add certificate**. Choose **DKMS signing certificate** for `/var/lib/dkms/mok.pub` or **Browse for a certificate file…** for another DER or PEM public certificate. Both options add a certificate to the monitoring list. Verify its SHA-256 fingerprint before trusting it. Never select a private key.
2. Select **Monitor certificate enrollment at startup**. For monitoring alone, leave automatic requests off.
3. For automatic recovery, enable enrollment requests and choose a dedicated password of 8 to 16 ASCII letters or digits. Remember the preboot keyboard layout. Never reuse a login password.
4. Optionally select automatic reboot. Start with one attempt. **Apply** authenticates through Polkit and enables or disables the installed systemd unit.
5. After applying settings, return to **Status**. **Check now** records the current state without importing or rebooting. **Enroll missing** explicitly requests enrollment for all enabled missing keys without rebooting. Both operate on the saved configuration.

Hover over an information button or activate it with the keyboard for help. In **Status**, green checks indicate enabled settings and red crosses indicate disabled settings. **Test password** compares a masked entry with the saved MOK password after administrator authentication. It ignores unsaved changes and leaves enrollment requests and retry counts untouched.

After a request, choose **Enroll MOK → Continue → Yes** in MokManager and enter the dedicated password.
Check the listed certificates before confirming. Remove unneeded entries from monitoring before intentionally deleting a MOK.
Removing an entry in MOK Watch leaves the firmware and existing requests unchanged.

## Recovery and trust

The GUI runs as the desktop user. The helper accepts administrator-approved certificate bytes and pins their SHA-256 fingerprints in root-owned `/etc/mok-watch/config.json`. Changes to the original files are flagged in the GUI. To rotate a key, remove the old entry and approve its replacement. The helper never imports from a source path.
A root-only SHA-512 crypt hash in `/etc/mok-watch/password.hash` is used with `mokutil --hash-file`. Clearing or changing the password applies to future requests.

The oneshot service checks Secure Boot and shim, avoids existing requests, records each attempt before importing, and compares the complete pending EFI certificate list with the selected batch before requesting a reboot. Unexpected results stop recovery. The recovery limit is shared across the batch. A successful check of all enabled keys or an explicit administrator reset clears the counter. Manual requests never reboot. Automatic reboots require a persistent writable state directory. Avoid rollback of that state across boots.

To skip the service once, append `mok-watch.disable=1` to the kernel command line in GRUB.
To disable it from a console, run `sudo systemctl disable mok-watch.service`.
For diagnostics use `journalctl -u mok-watch.service`.
Package installation leaves monitoring disabled. Purging the package removes settings, hash and history.

The **History** tab reads `/var/lib/mok-watch/history.sqlite`. It shows local times, board and BIOS details and certificate fingerprints. The original enrollment date of a previously enrolled key is unknown. A confirmation timestamp is when MOK Watch first observed an enrolled key after observing it missing. The public certificates, source paths and history are readable by local users.

## Build and test

```sh
sudo apt-get build-dep .
cmake -S . -B build
cmake --build build -j4
ctest --test-dir build --output-on-failure
dpkg-buildpackage -S -us -uc
sbuild --chroot-mode=unshare --dist=trixie ../mok-watch_0.1.5.dsc
```

The last command needs an existing trixie sbuild chroot. Substitute `--dist=sid` to build in a sid chroot.
For the optional amd64 Secure Boot integration test, run `bash tests/uefi.sh` after building.
It uses Debian's signed kernel with an xz-compressed efivarfs module, shim, signed GRUB, OVMF, QEMU, BusyBox, Python 3, OpenSSL, mokutil and cpio.
It creates a temporary guest with two generated certificates and a disposable firmware store.
Only the guest calls mokutil to change EFI variables. A guest systemctl stub records reboot requests.
The test covers queueing, an existing request and cancellation at the attempt limit. Interactive MokManager confirmation requires separate testing.

GitHub Actions builds, tests and installs the amd64 packages in separate trixie and sid containers. Version tags matching the Debian changelog prepare a draft release with both suite-labelled binaries, one shared Debian source package and SHA-256 checksums.

## License and dependencies

MOK Watch is distributed under the [MIT license](LICENSE).
The Debian package dynamically links the system Qt 6 libraries and uses the system SQLite driver.
It invokes Debian's mokutil, OpenSSL, systemd and Polkit utilities. No external binaries, libraries or firmware are bundled.
Debian supplies their source, copyright notices and license terms with the respective packages under `/usr/share/doc/`.
