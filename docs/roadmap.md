---
title: Roadmap
description: Where Hermes, Hestia RS and Hermes-KMS are going next, how priorities are chosen, and how to help shape them.
slug: /roadmap
mdx:
  format: mdx
---

import RoadmapBoard from './site/src/components/RoadmapBoard';
import {RoadmapLinks, PriorityOrder, Glance} from './site/src/components/RoadmapHero';

# Roadmap

Hermes turns a Linux PC into a game-streaming host. Hestia RS is the client
you play on, and Hermes-KMS is the virtual display driver that hands each
frame to the encoder without a copy. This page shows where the three are
heading next: what's being finished now, what comes after, and what's still
research.

Everything here is open for discussion. Priorities are set in public on
[#57](https://github.com/MrOz59/Hermes/issues/57), and the code lives in the
repositories below.

<RoadmapLinks />

<Glance facts={[
  {label: 'Latest Hermes release', value: '0.8.0 · Dec 1, 2026'},
  {label: 'Host platform', value: 'Linux'},
  {label: 'Hestia RS runs on', value: 'Linux (Wayland) · Android'},
  {label: 'Last reviewed', value: 'Dec 8, 2026'},
]} />

:::tip What's already here

This page covers work that hasn't shipped. For everything you can use today,
feature by feature with its caveats, see [Hermes status](product-roadmap.md)
and [Compatibility](compatibility.md).

:::

## Where we are today

A quick picture of the starting line, so the plans below make sense.

| Area | Shipped |
| --- | --- |
| Display and capture | Hermes-KMS zero-copy capture, validated with VA-API. KMS, wlroots and X11 capture. KWin capture for the sessions Hermes creates. GNOME virtual displays. |
| Picture | H.264, HEVC and AV1 on VA-API, NVENC and software. HDR10, HEVC and AV1 HDR10+, and Dolby Vision Profile 8.1 from Hermes-KMS. HDR game brightness matched to the client's display. Experimental PyroWave on Vulkan. |
| Network | Error correction that adapts to each client's loss reports. An authenticated bandwidth test before launch, a host media-encryption policy, UPnP, dual-stack media listeners, and per-device approval for direct internet connections (new on main). |
| Sessions | Isolated sessions and detached KWin desktops (experimental), login-screen streaming, and power inhibitors while a client is connected. |
| Input and audio | Seven controller profiles, touch, and microphone from the client. |
| Setup and diagnostics | A refreshed web UI, installer fixes across distributions, a readiness check that walks display, capture, GPU and encoder before a client connects, and a shareable diagnostic report. |
| Hestia RS | HDR10, HDR10+ and Dolby Vision Profile 8.1 on Android, an HDR compatibility check, media encryption by default, a bandwidth test before launch, named connections per host, a movable statistics overlay, video loss reports to the host, per-stage latency diagnostics, surround settings and pen input. |

## How we decide

When two pieces of work compete for time, they're weighed in this order:

<PriorityOrder />

Since 0.7.0 the focus has been fixing what people report before adding
features, and that still holds. Every new idea also has to pass one test:

> **Does it make streaming on Linux smoother, easier or more dependable?**

A feature isn't worth adding just because other streaming software has it.

## The core always works

New work never comes at the cost of the basics. Before each release, these
paths should be checked on real hardware:

| Path | What's checked |
| --- | --- |
| Hermes-KMS capture | The virtual display, zero-copy into the encoder, HDR10 |
| KWin sessions | Isolated sessions and detached desktops, captured over PipeWire |
| wlroots and X11 capture | Sway, Hyprland, labwc and X11 desktops |
| Encoders | VA-API, NVENC, software, and PyroWave on Vulkan |
| Input and audio | Controllers, keyboard and mouse, touch, microphone |
| Remote play | LAN, VPN and direct internet connections |

The readiness check already covers part of this automatically. The plan is to
turn the table into a short release checklist and grow the
[compatibility](compatibility.md) tiers from community reports.

## The board

Four lanes, soonest first. Each card says which part of the stack it belongs
to and how far along it is. **In review** and **Draft PR** link to code you
can try or comment on today.

<RoadmapBoard />

## In more detail

### Hermes

**Now.** Make every stream start and stay smooth: the first-frame wait in
[#210](https://github.com/MrOz59/Hermes/issues/210), HDR lag at high bitrates
in [#56](https://github.com/MrOz59/Hermes/issues/56), and repeated keys when
typing quickly in [#157](https://github.com/MrOz59/Hermes/issues/157). Bring
Hermes and Hermes-KMS together as one install
([#44](https://github.com/MrOz59/Hermes/issues/44)), restore login-screen
streaming with Hermes-KMS 0.4.1
([#191](https://github.com/MrOz59/Hermes/issues/191)), verify Steam Deck and
image-based distributions ([#2](https://github.com/MrOz59/Hermes/issues/2)),
and finish dual-stack IPv6 ([#195](https://github.com/MrOz59/Hermes/issues/195)).
Controller state for launchers ([#179](https://github.com/MrOz59/Hermes/issues/179))
is already in review as [#183](https://github.com/MrOz59/Hermes/pull/183).

**Next.**

- **Bitrate that follows the network.** Hermes already tunes error correction
  from the loss reports clients send. Using the same reports for bitrate lets
  Wi-Fi and mobile streams soften for a moment instead of stuttering. It works
  with existing clients.
- **Native KWin capture** of the logged-in KDE desktop, item 6 on #57. It
  streams through KMS capture today.
- **A client-drawn cursor.** Hermes-KMS already delivers the cursor separately
  from the picture.
- **Resolution changes mid-stream**, without reconnecting.
- **More per-device settings.** Each paired device already keeps its display
  mode and permissions; controller type and mouse behaviour come next.
- **NVIDIA without the extra copy**, in draft as
  [#66](https://github.com/MrOz59/Hermes/pull/66) and
  [Hermes-KMS #15](https://github.com/MrOz59/Hermes-KMS/pull/15).

**Later.** Vulkan Video encoding for H.264, HEVC and AV1. Portal capture for
existing GNOME and other desktops. Shared sessions, where a second device joins
a running game. A machine-readable API schema and live event feed alongside the
existing [HTTP API](api.md) docs.

### Hestia RS

Hestia RS already has HDR, loss reporting and detailed diagnostics. The next
work is about how the stream feels in your hands:

- **Frame pacing** to the display. Today the newest decoded frame always wins.
- **Audio loss recovery** using the error-correction packets the host already
  sends.
- **Microphone, controller gyro and touchpads, and mouse capture** for games
  that lock the pointer.
- **More platforms.** A polished Linux desktop client first, then Windows,
  macOS and iOS.

Longer term, [hestia-rs #33](https://github.com/MrOz59/hestia-rs/issues/33)
plans a QUIC transport with GameStream kept as the fallback; the first
evaluation of QUIC datagrams and path migration landed in
[hestia-rs #96](https://github.com/MrOz59/hestia-rs/pull/96). The client's own
plan is in the [Hestia RS roadmap](/companions/hestia-rs/roadmap).

### Hermes-KMS

The driver stays opt-in and experimental until it's validated on real hardware.
Its [own roadmap](/companions/hermes-kms/roadmap) lists what comes next:

- Validation of several sessions and outputs at once.
- Direct buffer import on NVIDIA.
- NV12 and P010 scanout.
- Encoding only the parts of the screen that changed.
- Compositors beyond KWin, and real-host checks of separate cursor composition.

### Exploring

- **PyroWave for wired LAN** ([#53](https://github.com/MrOz59/Hermes/issues/53)).
  It encodes in a fraction of a millisecond but needs several hundred megabits
  per second. It stays an option until fair benchmarks against HEVC and AV1
  show where it wins.
- **Internet play with no VPN at all.** Devices find each other and connect
  directly, with a relay you host yourself as the fallback.
- **Playing in a browser**, with nothing to install.

## How we compare

We looked at what other open-source and commercial streaming software offers
and kept only what passes the test above.

| Feature | Hermes stack today | Plan |
| --- | --- | --- |
| HDR10, HDR10+ and Dolby Vision on a Linux host | ✅ Yes | Validate on more GPUs |
| Virtual display on any compositor, even the login screen | ✅ With Hermes-KMS | Default once validated |
| Error correction that adapts to loss | ✅ Yes | Add adaptive bitrate |
| Per-device approval for internet connections | ✅ New on main | Ships in the next release |
| Microphone from the client | ✅ Host side | Add to Hestia RS |
| Isolated sessions and detached desktops | 🧪 Experimental | Validate with several clients |
| Native KWin capture of the logged-in desktop | ◐ KMS capture today | Next |
| Adaptive bitrate | — | Next |
| Client-drawn cursor | — | Next |
| Portal capture | — | Later |
| Vulkan Video encoding | ◐ PyroWave only | Later |
| Clients on Windows, macOS, iOS and browsers | ◐ Linux and Android | Later and Exploring |
| Internet play without VPN or port forwarding | ◐ UPnP and port forwarding | Exploring |
| Windows host features | — | Not planned. Hermes is Linux-first. |

## Open questions

- **X11.** The plan in #57 keeps X11 working without growing it. Some
  discussions argue for going Wayland-only. That should be decided in the open.
- **Which client platform comes first** after Linux and Android.

## Get involved

- **Weigh in on [#57](https://github.com/MrOz59/Hermes/issues/57).** What's your
  biggest problem today? Is anything ranked too high or too low?
- **Test on your hardware.** A report from an untested distribution, desktop
  or GPU on the [compatibility](compatibility.md) page is one of the most
  useful things you can send.
- **Pick something up.** Issues labelled
  [help wanted](https://github.com/MrOz59/Hermes/labels/help%20wanted) are a good
  place to start.
