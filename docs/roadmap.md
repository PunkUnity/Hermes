---
title: Roadmap
description: What's next for Hermes, Hestia RS and Hermes-KMS, why it's in that order, and how to help decide.
slug: /roadmap
mdx:
  format: mdx
---

import RoadmapBoard from './site/src/components/RoadmapBoard';

# Roadmap

This page is about what hasn't been built yet. For everything Hermes can already
do, start with the [Hermes documentation](https://mroz59.github.io/Hermes/) and
the [Hermes status](product-roadmap.md) page, which lists each shipped feature
with its caveats.

The stack has three parts. **Hermes** is the Linux host that streams your games.
**Hestia RS** is the client you play on. **Hermes-KMS** is the virtual display
driver that lets Hermes hand frames to the encoder without copying them. Each
part also keeps its own detailed plan:

- [Hestia RS roadmap](/companions/hestia-rs/roadmap)
- [Hermes-KMS roadmap](/companions/hermes-kms/roadmap)

:::note

Nothing here has a release date. Plans change as people test, report and
contribute. The lanes show order, not deadlines.

:::

## How we decide

When two pieces of work compete for time, they're weighed in this order, agreed
in the open in [#57](https://github.com/MrOz59/Hermes/issues/57):

1. **Reliability.** What exists has to work every time.
2. **Compatibility.** More distributions, desktops and GPUs.
3. **Installation.** Fewer steps, clearer errors.
4. **Capture architecture.** Clean foundations for new backends.
5. **Experience.** Settings, diagnostics and polish.
6. **Advanced features.**
7. **Experimental technology.**

Since 0.7.0 the focus has been fixing what people report before adding
features, and that still holds. New ideas also have to pass one test: **does it
make streaming on Linux smoother, easier or more dependable?** A feature isn't
worth adding just because other streaming software has it.

## The core always works

New work never comes at the cost of the basics. Before each release, these paths
should be checked on real hardware:

| Path | What it covers |
| --- | --- |
| Hermes-KMS capture | The virtual display, zero-copy into the encoder, HDR10 |
| KWin sessions | Isolated sessions and detached desktops, captured over PipeWire |
| wlroots and X11 capture | Sway, Hyprland, labwc and X11 desktops |
| Encoders | VA-API, NVENC, software, and PyroWave on Vulkan |
| Input and audio | Controllers, keyboard and mouse, touch, microphone |
| Remote play | LAN, VPN and direct internet connections |

Hermes already runs a readiness check that walks the display, capture, GPU and
encoder chain before a client connects. The plan is to turn the table above into
a short release checklist and grow the [compatibility](compatibility.md) tiers
from community reports.

## What's coming

<RoadmapBoard />

### Now

The current release cycle is about finishing and hardening:

- **Streams that always start.** Fix the remaining cases where a stream waits
  on its first frame ([#210](https://github.com/MrOz59/Hermes/issues/210)) or
  lags at high HDR bitrates ([#56](https://github.com/MrOz59/Hermes/issues/56)),
  and make every fallback explain itself.
- **One install for Hermes and Hermes-KMS.** Detect the driver, check versions,
  and say plainly what works without it
  ([#44](https://github.com/MrOz59/Hermes/issues/44)).
- **Steam Deck and image-based distributions** such as SteamOS and Bazzite
  ([#2](https://github.com/MrOz59/Hermes/issues/2)).
- **Remote play without a VPN.** Finish moving the remaining sockets to
  dual-stack IPv6 ([#195](https://github.com/MrOz59/Hermes/issues/195)),
  per-device approval
  for direct internet connections
  ([#222](https://github.com/MrOz59/Hermes/pull/222)), and a guide to ports,
  UPnP and router setup.
- **Controller state for game launchers**
  ([#179](https://github.com/MrOz59/Hermes/issues/179)), so launch scripts
  can see which controllers a client brought.

### Next

These ideas are proven elsewhere and fit Hermes well:

- **Bitrate that follows the network.** Hermes already adjusts error correction
  to packet loss, using reports clients send today. Doing the same for bitrate
  lets Wi-Fi and mobile streams get softer for a moment instead of stuttering,
  and it works with existing clients.
- **Native KWin capture of your logged-in desktop.** Your KDE desktop can
  already be streamed through KMS capture, and Hermes already captures the
  KWin sessions it creates through KWin itself. Using KWin for the logged-in
  desktop too is item 6 on [#57](https://github.com/MrOz59/Hermes/issues/57).
- **A cursor drawn by the client.** Hermes-KMS already delivers the cursor
  separately from the picture, so the client can draw it with no added delay.
- **Change resolution mid-stream** without reconnecting.
- **More per-device settings.** Each paired device already keeps its own
  display mode and permissions. Controller type and mouse behaviour are the
  natural next additions.
- **NVIDIA without the extra copy.** Hand frames straight to NVENC, as already
  happens on AMD and Intel
  ([#66](https://github.com/MrOz59/Hermes/pull/66),
  [Hermes-KMS #15](https://github.com/MrOz59/Hermes-KMS/pull/15)).

For **Hestia RS**, the next work is about how the stream feels:

- Pace frames to your display. Today the newest decoded frame always wins.
- Recover audio from lost packets. Video loss is already reported to the
  host; audio error-correction packets are not used yet.
- Microphone, controller gyro and touchpads, and mouse capture for games
  that lock the pointer.

### Later

- **Vulkan Video encoding.** Vulkan already powers PyroWave. Next is using it
  for everyday H.264, HEVC and AV1 encoding, next to VA-API and NVENC.
- **Portal capture** of an existing desktop on GNOME and other compositors.
  GNOME virtual displays already work; this covers streaming the desktop you
  are already using.
- **Several virtual displays at once.** Multi-output is already available as
  an experimental option. Next is validating it on real hardware and making it
  dependable ([#10](https://github.com/MrOz59/Hermes/issues/10)).
- **Hestia RS on more devices.** A polished Linux desktop client first, then
  Windows, macOS and iOS.
- **Share a session.** Let a second device join a running game.
- **A machine-readable API schema and a live event feed**, building on the
  existing HTTP API docs, so launchers, dashboards and scripts can follow what
  Hermes is doing without polling.

### Exploring

These are research. Promising, not promised:

- **PyroWave for wired LAN** ([#53](https://github.com/MrOz59/Hermes/issues/53)).
  It encodes in a fraction of a millisecond but needs several hundred megabits
  per second. It stays an option until fair benchmarks against HEVC and AV1
  show where it wins.
- **A next-generation transport for Hestia** over QUIC, with modern congestion
  control and GameStream kept as the fallback
  ([hestia-rs #33](https://github.com/MrOz59/hestia-rs/issues/33)).
- **Internet play with no VPN at all.** Devices find each other and connect
  directly, with a relay you host yourself as the fallback.
- **Playing in a browser**, with nothing to install.

### Hermes-KMS

The driver's own roadmap lists what comes next: real-hardware validation of
several sessions and outputs at once, direct buffer import on NVIDIA, NV12 and
P010 scanout, encoding only the parts of the screen that changed, and coverage
beyond KWin. It stays opt-in and experimental until that validation is done.

## How we compare

We looked at what other open-source and commercial streaming software offers,
and kept only what passes the "smoother, easier or more dependable" test.

| Feature | Hermes stack today | Plan |
| --- | --- | --- |
| HDR10, HDR10+ and Dolby Vision on a Linux host | Yes | Keep validating on more GPUs |
| Virtual display that works on any compositor, even the login screen | Yes, with Hermes-KMS | Make it the default once validated |
| Error correction that adapts to packet loss | Yes | Add adaptive bitrate (Next) |
| Microphone from the client | Yes | Add to Hestia RS (Next) |
| Isolated sessions and detached desktops | Yes, experimental | Validate several clients at once |
| Native KWin capture of the logged-in KDE desktop | KMS capture today; KWin capture for Hermes-created sessions | Next |
| Adaptive bitrate | No | Next |
| Client-drawn cursor | No | Next |
| Portal capture for GNOME and others | No | Later |
| Vulkan Video encoding | Vulkan is used for PyroWave only | Later |
| Clients on Windows, macOS, iOS and browsers | Linux and Android | Later and Exploring |
| Internet play without VPN or port forwarding | Port forwarding and UPnP | Exploring |
| Windows host features | — | Not planned. Hermes is Linux-first. |

## Open questions

- **X11.** The current plan keeps X11 working without growing it. Some
  discussions argue for going Wayland-only. That needs a decision in the open.
- **Which client platform comes first** after Linux and Android.

## Help shape it

- **Tell us what matters to you** on [#57](https://github.com/MrOz59/Hermes/issues/57).
  What's your biggest problem today? Is anything ranked too high or too low?
- **Test on your hardware.** [Compatibility](compatibility.md) shows what has
  been verified and what nobody has tried yet. A report from an untested
  distribution, desktop or GPU is one of the most useful things you can send.
- **Pick something up.** Issues labelled
  [help wanted](https://github.com/MrOz59/Hermes/labels/help%20wanted) are a good
  place to start.
