# Pixel SDR and HDR10 check

This Haven build combines the three draft HDR10 changes, the Vivid dashboard,
and the existing signed **Hestia RS (test)** app. The driver package builds
Hermes-KMS `9b4ad47`. The Android app shows build `261d87e` in **Settings → About**.
The build signs the APK using the existing test signing file on Haven.
The host reports the commit of this checkout when Hermes starts.
[Driver PR](https://github.com/MrOz59/Hermes-KMS/pull/32) ·
[Host PR](https://github.com/MrOz59/Hermes/pull/203) ·
[Client PR](https://github.com/MrOz59/hestia-rs/pull/80)

## Build on Haven

Run from the **Haven SSH tab**. Build output and logs go into
`~/hermes-hdr10-pixel-build`. The install command updates the host and DKMS
packages. End active streams before installing. Reboot afterward so the test
uses the updated driver.

```fish
git clone -b try/pixel-hdr10-vivid https://github.com/PunkUnity/Hermes.git ~/hermes-hdr10-pixel # d6Q4n8Xm
```

```fish
bash ~/hermes-hdr10-pixel/tools/pixel-hdr-test/build.sh # T6h9B4c2
```

```fish
bash ~/hermes-hdr10-pixel/tools/pixel-hdr-test/build.sh install # f2G8w5Q1
```

After reboot, sign into the KDE desktop and run this in the Haven SSH tab.

```fish
bash ~/hermes-hdr10-pixel/tools/pixel-hdr-test/build.sh verify # m7R3k9Ls
```

In the output, `hdr_enable=Y color_depth=0` shows the new defaults.
`color_depth=10` indicates an existing override. It still allows the Pixel
toggle comparison. The default settings passed the separate driver VM test.

## Install on the Pixel

Run this in the **local Termux tab** with access to Haven.

```sh
scp haven:hermes-hdr10-pixel-build/apks/hestia-rs-test-arm64.apk ~/storage/downloads/ # p5V9t2Ja
```

Open **Files → Downloads**, select the APK and tap **Update**. Confirm
`261d87e` in **Hestia RS (test) → Settings → About**.

## Build for Usman’s TCL

The TCL uses the 32-bit Android build. Run this from the **Haven SSH tab**
to make the second APK using the same client revision and test signer.

```fish
bash ~/hermes-hdr10-pixel/tools/pixel-hdr-test/build.sh apk-tv # j3V7bD4k
```

The file to share is
`~/hermes-hdr10-pixel-build/apks/hestia-rs-test-armeabi-v7a.apk`.
Usman can open **Hestia RS (test)** as a separate app and pair it with
his host. For the same test on Fedora 45, use the Hermes and Hermes-KMS
draft builds on that host as well. [Hermes Fedora build](https://github.com/MrOz59/Hermes/actions/runs/47195343575) ·
[Hermes-KMS Fedora package](https://github.com/MrOz59/Hermes-KMS/actions/runs/47195154380)

## Test the HDR switch

Use Haven’s KDE Wayland desktop with **Hermes-KMS** selected in the Hermes
Web UI. On the Pixel use the same Haven entry, Wi-Fi connection and **Desktop**
app for each run. In Hestia set **Virtual display**, **Hardware decoding** and
**Direct video** on. Select **HEVC**, **1920 × 1080**, **60 fps**, and **15 Mbps**.

| Run | HDR in Hestia | Action | Expected report |
| --- | --- | --- | --- |
| 1 | Off | Launch Desktop | `host HDR mode: false`, `ten_bit: false` |
| 2 | On | Resume Desktop | `host HDR mode: true`, `ten_bit: true` |
| 3 | Off | Resume Desktop | `host HDR mode: false`, `ten_bit: false` |

Keep the picture moving for about 30 seconds each time. Use **Disconnect** and
save the stream report after each run. Disconnect leaves Desktop available to
resume. The second and third runs exercise switching modes on a running app.
If a run freezes, save its report as well.

On Haven this shows the corresponding host-side mode changes.

```fish
journalctl --user -b -u hermes.service --grep 'scanout confirmed|Color coding:' --no-pager # h4Nb7M2x
```

The HDR run should show `scanout confirmed HDR` and HDR colour coding. The
checker verifies the app revision, virtual display, negotiated video, host HDR
mode, and video output near the end of each report. It also checks the Pixel’s
colour tags when MediaCodec reports them.

```sh
python3 ~/hermes-hdr10-pixel/tools/pixel-hdr-test/check-reports.py sdr.txt hdr10.txt sdr-reconnect.txt # c8P3qG5n
```
