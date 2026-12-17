# MOK Watch

After a BIOS update, Secure Boot may stop trusting the certificate used to sign kernel modules such as your NVIDIA driver. MOK Watch checks your selected Machine Owner Key (MOK) certificates when Debian starts. If one is missing, it can request enrollment and optionally restart the computer.

**You approve the certificate at the computer before Debian starts.** On the next boot, look for a blue screen called **MokManager**. Use the keyboard to review the request and enter the MOK password you set in MOK Watch. [See the steps below](#approve-a-certificate-at-boot).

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

From the download directory, run the command for your Debian version.

**Debian 13 (trixie)**

```sh
sudo apt install ./mok-watch_0.1.5_amd64.deb
```

**Debian unstable (sid)**

```sh
sudo apt install ./mok-watch_0.1.5_sid_amd64.deb
```

Open **MOK Watch** from the desktop application menu or run `mok-watch` in a terminal. Monitoring is off on a fresh install.

1. Open **Settings → Add certificate**. Choose **DKMS signing certificate** for `/var/lib/dkms/mok.pub` or **Browse for a certificate file…** for another DER or PEM public certificate. Verify its SHA-256 fingerprint. Never select a private key.
2. Select **Monitor certificate enrollment at startup** to check certificates and record the results in **History**. This option alone never requests enrollment or reboots the computer.
3. For automatic recovery, enable **Automatically request enrollment of missing keys**. Set a dedicated MOK password of 8 to 16 ASCII letters or digits. Use a password you can type on the preboot keyboard layout. Never reuse your login password.
4. Choose whether to reboot automatically. Start with one attempt. Without automatic reboot, the request waits for your next restart.
5. Click **Apply** and authenticate as an administrator. Open **Status** to see the saved configuration and current certificate status. If the certificate already shows **Enrolled**, no further action is needed.

### Check or request enrollment manually

| Action | What happens |
| --- | --- |
| **Refresh** | Updates the display without writing to History. |
| **Status → Check now** | Checks the saved certificates and records the result. It never requests enrollment or reboots. |
| **Status → Enroll missing** | Queues the missing selected certificates. Restart the computer yourself when you are ready to approve them. |
| **Settings → Test password** | Checks the password you enter against the saved MOK password after administrator authentication. It leaves the password, requests and retry count unchanged. |

## Approve a certificate at boot

MokManager is a menu that runs before the operating system loads. A pending enrollment request makes it appear during startup. You do not need to enter BIOS setup or open another Debian application.

1. **Watch the screen as the computer restarts.** When you see **Press any key to perform MOK management**, press a key before the countdown ends.
2. In the blue **Perform MOK management** menu, use the arrow keys to select **Enroll MOK** and press **Enter**.
3. Use **View key** to review each pending certificate. If you see an unexpected certificate, leave the menu without approving the request. Otherwise select **Continue**, then **Yes** when asked whether to enroll the keys.
4. Enter the **MOK password** you saved in MOK Watch when the request was created and press **Enter**. Your desktop login and administrator passwords serve a different purpose. The keyboard layout may differ from your desktop layout.
5. Choose **Reboot**. Once Debian starts, open **MOK Watch → Status** and check that each selected certificate shows **Enrolled**.

**Missed the countdown?** Let Debian start and check **Status**. If the request is still pending, restart and watch for the prompt. If the certificate shows **Missing**, use **Enroll missing** to submit a new request and restart. A skipped confirmation can use up the automatic attempt limit.

## Reading the interface

Green checks in **Status** indicate enabled settings and red crosses indicate disabled settings. Hover over an information button or activate it with the keyboard for help. **Settings → Appearance** offers **System**, **Light** and **Dark**. System follows the desktop portal’s color preference and falls back to Qt when unavailable. Changing only the theme requires no administrator authentication.

## Recovery and trust

Remove a certificate from monitoring before intentionally deleting it from the MOK list. Removing it in MOK Watch leaves the firmware and existing requests unchanged.

The GUI runs as the desktop user. The helper accepts administrator-approved certificate bytes and pins their SHA-256 fingerprints in root-owned `/etc/mok-watch/config.json`. Changes to the original files are flagged in the GUI. To rotate a key, remove the old entry and approve its replacement. The helper never imports from a source path.
A root-only SHA-512 crypt hash in `/etc/mok-watch/password.hash` is used with `mokutil --hash-file`. Clearing or changing the password applies to future requests.

The oneshot service checks Secure Boot and shim, avoids existing requests, records each attempt before importing, and compares the complete pending EFI certificate list with the selected batch before requesting a reboot. Unexpected results stop recovery. The recovery limit is shared across the batch. A successful check of all enabled keys or an explicit administrator reset clears the counter. Manual requests never reboot. Automatic reboots require a persistent writable state directory. Avoid rollback of that state across boots.

To skip the service once, append `mok-watch.disable=1` to the kernel command line in GRUB.
To disable it from a console, run `sudo systemctl disable mok-watch.service`.
For diagnostics use `journalctl -u mok-watch.service`.
Purging the package removes settings, hash and history.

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

## Development

ClemensOSS used OpenAI Codex with GPT-6.3 Astra (`gpt-6.3-astra`) to write the application, tests, Debian packaging and documentation. The `Co-Authored-By` and `AI-Model` trailers identify the assistant and the model used for each commit.

## License and dependencies

MOK Watch is distributed under the [MIT license](LICENSE).
The Debian package dynamically links the system Qt 6 libraries and uses the system SQLite driver.
It invokes Debian's mokutil, OpenSSL, systemd and Polkit utilities. No external binaries, libraries or firmware are bundled.
Debian supplies their source, copyright notices and license terms with the respective packages under `/usr/share/doc/`.
