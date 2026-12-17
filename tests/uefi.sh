#!/bin/bash
set -euo pipefail

kernelVersion=${1:-$(uname -r)}
workspace=$(mktemp -d)
trap 'rm -rf "$workspace"' EXIT
cp build/mok-watch-helper "$workspace/helper"
cd "$workspace"
mkdir -p guest/{dev,sys,proc,tmp,etc,bin,usr/bin,lib64} fat/EFI/{BOOT,debian}
mv helper guest/
cp /usr/share/OVMF/OVMF_VARS_4M.ms.fd vars.fd
cp /usr/lib/shim/shimx64.efi.signed fat/EFI/BOOT/BOOTX64.EFI
cp /usr/lib/shim/mmx64.efi.signed fat/EFI/BOOT/mmx64.efi
cp /usr/lib/grub/x86_64-efi-signed/grubx64.efi.signed fat/EFI/BOOT/grubx64.efi
cp "/boot/vmlinuz-$kernelVersion" fat/linux
cat > fat/EFI/debian/grub.cfg <<'GRUB'
serial --unit=0 --speed=115200
terminal_output serial
echo starting
linux /linux console=ttyS0 quiet panic=-1
initrd /ram
boot
GRUB
cp fat/EFI/debian/grub.cfg fat/EFI/BOOT/
cd guest
cp /usr/bin/busybox bin/
xzcat "/lib/modules/$kernelVersion/kernel/fs/efivarfs/efivarfs.ko.xz" > efivarfs.ko
cp --parents /usr/bin/{mokutil,openssl} /usr/lib/x86_64-linux-gnu/qt6/plugins/{sqldrivers/libqsqlite,tls/libqopensslbackend}.so .
ldd helper bin/busybox usr/bin/* usr/lib/*/qt6/plugins/*/*.so | awk '/=> \//{print $3} /lib64\/ld-linux/{print $1}' | sort -u | xargs cp -L --parents -t .
cat > usr/bin/systemctl <<'STUB'
#!/bin/sh
echo "systemctl $*" >/dev/console
STUB
chmod +x usr/bin/systemctl
ln -sf busybox bin/sh
cat > init <<'INIT'
#!/bin/sh
export PATH=/bin:/usr/bin
/bin/busybox --install -s /bin
mount -t proc proc /proc
mount -t sysfs sys /sys
mount -t devtmpfs dev /dev
insmod /efivarfs.ko
mount -t efivarfs efivarfs /sys/firmware/efi/efivars
mokutil --sb-state
/helper --save </request
ls -l /etc/mok-watch/
test "$(stat -c %a /etc/mok-watch/password.hash)" = 600 && echo hash-protected
before=$(sha256sum /etc/mok-watch/* /var/lib/mok-watch/history.sqlite)
test "$(/helper --verify-password </request)" = match &&
	test "$(echo '{"password":"WrongPassword"}' | /helper --verify-password)" = mismatch &&
	test "$before" = "$(sha256sum /etc/mok-watch/* /var/lib/mok-watch/history.sqlite)" &&
	echo verification-passed
/helper --check
export INVOCATION_ID=guest
/helper --boot
/helper --boot
mokutil --list-new --short
mokutil --revoke-import
/helper --boot
echo finished
poweroff -f
INIT
chmod +x init
for i in 1 2
do
	openssl req -new -x509 -newkey rsa:2048 -nodes -keyout /dev/null -subj /CN=Guest$i -outform DER -out $i.der 2>/dev/null
done
python3 - <<'PY' > request
import json,base64,hashlib
print(json.dumps(dict(keys=[dict(der=base64.b64encode(k).decode(),enabled=True,sha256=hashlib.sha256(k).hexdigest()) for k in (open('1.der','rb').read(),open('2.der','rb').read())],limit=1,monitor=True,automatic=True,reboot=True,password='GuestTest123')))
PY
find . | cpio -o -H newc | gzip -1 > ../fat/ram
cd ..
timeout 120 qemu-system-x86_64 -machine q35,smm=on -cpu max -m 1024 \
	-drive if=pflash,format=raw,unit=0,file=/usr/share/OVMF/OVMF_CODE_4M.ms.fd,readonly=on \
	-drive if=pflash,format=raw,unit=1,file=vars.fd \
	-drive file=fat:ro:fat,format=raw,if=virtio,readonly=on -display none -serial stdio -no-reboot >guest.log 2>&1

cat guest.log
grep -q hash-protected guest.log
grep -q verification-passed guest.log
grep -q 'SecureBoot enabled' guest.log
grep -q 'Guest1' guest.log
grep -q 'Guest2' guest.log
grep -q 'Another MOK request is pending' guest.log
grep -q 'Attempt limit reached' guest.log
test "$(grep -c 'systemctl --no-block reboot' guest.log)" = 1
