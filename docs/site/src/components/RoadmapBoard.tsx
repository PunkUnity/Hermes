import styles from './RoadmapBoard.module.css'

type Link = { label: string, href: string }
type Area = 'Hermes' | 'Hestia RS' | 'Hermes-KMS'
type Status = 'Planned' | 'In review' | 'Draft PR' | 'Experimental' | 'Research'
type Item = { title: string, area: Area, status: Status, detail: string, links?: Link[] }
type Lane = { key: string, title: string, summary: string, items: Item[] }

const repo = { hermes: 'Open-Pantheon/Hermes', hestia: 'Open-Pantheon/hestia', kms: 'Open-Pantheon/Hermes-KMS' }
const gh = (r: keyof typeof repo, n: number, kind: 'issues' | 'pull' = 'issues'): Link => ({
  label: `${r === 'hermes' ? '' : r === 'hestia' ? 'hestia-rs ' : 'KMS '}#${n}`,
  href: `https://github.com/${repo[r]}/${kind}/${n}`,
})

/**
 * Roadmap lanes. Only work that has not shipped belongs here; shipped features
 * live on the Hermes status page. Edit the data; the page only renders it.
 * Last checked against Hermes main 4f618a5, Hestia RS main 451f493 and
 * Hermes-KMS main 43f7d57 (2026-12-08).
 */
export const lanes: Lane[] = [
  {
    key: 'now',
    title: 'Now',
    summary: 'Finishing and hardening what people already use.',
    items: [
      { title: 'Streams that always start', area: 'Hermes', status: 'Planned',
        detail: 'Close the cases where a stream waits for its first frame or lags at high HDR bitrates, and make every fallback explain itself.',
        links: [gh('hermes', 210), gh('hermes', 56)] },
      { title: 'Typing without repeated keys', area: 'Hermes', status: 'Planned',
        detail: 'Keys can repeat or drop when typing quickly from some clients. Input from one device should always be handled in order.',
        links: [gh('hermes', 157)] },
      { title: 'One install for Hermes and Hermes-KMS', area: 'Hermes-KMS', status: 'Planned',
        detail: 'Detect the driver, check versions match and say plainly what works without it.',
        links: [gh('hermes', 44)] },
      { title: 'Login-screen streaming with Hermes-KMS 0.4.1', area: 'Hermes', status: 'Planned',
        detail: 'Let the pre-login stream reach the host display card before anyone signs in.',
        links: [gh('hermes', 191)] },
      { title: 'Steam Deck and image-based distros', area: 'Hermes', status: 'Planned',
        detail: 'Move SteamOS, Bazzite and Silverblue from partial to verified support.',
        links: [gh('hermes', 2)] },
      { title: 'Remote play, finished', area: 'Hermes', status: 'Planned',
        detail: 'Dual-stack IPv6 on the remaining sockets and a plain guide to ports, UPnP and routers.',
        links: [gh('hermes', 195)] },
      { title: 'Controller state for launchers', area: 'Hermes', status: 'In review',
        detail: 'Let launch scripts see which controllers a client brought.',
        links: [gh('hermes', 179), gh('hermes', 183, 'pull')] },
    ],
  },
  {
    key: 'next',
    title: 'Next',
    summary: 'Proven ideas that fit Hermes and are worth the work.',
    items: [
      { title: 'Bitrate that follows the network', area: 'Hermes', status: 'Planned',
        detail: 'Error correction already adapts to loss. Bitrate should too, so Wi-Fi and mobile streams soften instead of stuttering.' },
      { title: 'Native KWin capture', area: 'Hermes', status: 'Planned',
        detail: 'The logged-in KDE desktop streams through KMS capture today. Use KWin itself, as Hermes already does for the sessions it creates.' },
      { title: 'A cursor drawn by the client', area: 'Hermes', status: 'Planned',
        detail: 'Hermes-KMS already delivers the cursor separately, so the client can draw it with no added delay.' },
      { title: 'Change resolution mid-stream', area: 'Hermes', status: 'Planned',
        detail: 'Rotate a tablet or resize a window without reconnecting.' },
      { title: 'NVIDIA without the extra copy', area: 'Hermes-KMS', status: 'Draft PR',
        detail: 'Hand frames straight to NVENC, as already happens with VA-API.',
        links: [gh('hermes', 66, 'pull'), gh('kms', 15, 'pull')] },
      { title: 'Smoother frames', area: 'Hestia RS', status: 'Planned',
        detail: 'Pace frames to the display and recover audio from lost packets.' },
      { title: 'Complete input', area: 'Hestia RS', status: 'Planned',
        detail: 'Microphone, controller gyro and touchpads, and mouse capture for games that lock the pointer.' },
    ],
  },
  {
    key: 'later',
    title: 'Later',
    summary: 'Bigger pieces that build on the work above.',
    items: [
      { title: 'Vulkan Video encoding', area: 'Hermes', status: 'Planned',
        detail: 'Vulkan already runs PyroWave. Use it for H.264, HEVC and AV1 next to VA-API and NVENC.' },
      { title: 'Portal capture', area: 'Hermes', status: 'Planned',
        detail: 'Stream an existing GNOME desktop and other compositors through the desktop portal.' },
      { title: 'Dependable multi-display', area: 'Hermes-KMS', status: 'Experimental',
        detail: 'Multi-output is already an opt-in option. Validate it on real hardware.',
        links: [gh('hermes', 10)] },
      { title: 'Hestia RS on more devices', area: 'Hestia RS', status: 'Planned',
        detail: 'A polished Linux desktop client, then Windows, macOS and iOS.' },
      { title: 'Shared sessions', area: 'Hermes', status: 'Planned',
        detail: 'Let a second device join a running game.' },
    ],
  },
  {
    key: 'exploring',
    title: 'Exploring',
    summary: 'Research. Promising, not promised.',
    items: [
      { title: 'PyroWave for wired LAN', area: 'Hermes', status: 'Experimental',
        detail: 'Encodes in a fraction of a millisecond at hundreds of megabits. Fair benchmarks decide its future.',
        links: [gh('hermes', 53)] },
      { title: 'A QUIC transport', area: 'Hestia RS', status: 'Research',
        detail: 'Modern congestion control, with GameStream kept as the fallback.',
        links: [gh('hestia', 33)] },
      { title: 'Internet play with no VPN', area: 'Hermes', status: 'Research',
        detail: 'Devices find each other and connect directly, with a self-hosted relay as the fallback.' },
      { title: 'Play in a browser', area: 'Hestia RS', status: 'Research',
        detail: 'A client with nothing to install.' },
    ],
  },
]

export default function RoadmapBoard({ columns = lanes }: { columns?: Lane[] }) {
  return (
    <ol className={styles.board} aria-label="Roadmap lanes, soonest first">
      {columns.map((lane) => (
        <li key={lane.key} className={`${styles.column} ${styles[lane.key] ?? ''}`}>
          <div className={styles.header}>
            <h3 className={styles.title}>{lane.title}</h3>
            <p className={styles.summary}>{lane.summary}</p>
            <span className={styles.count}>{lane.items.length} items</span>
          </div>
          <ul className={styles.items}>
            {lane.items.map((item) => (
              <li key={item.title} className={styles.card}>
                <div className={styles.meta}>
                  <span className={styles.area}>{item.area}</span>
                  <span className={styles.status} data-status={item.status}>{item.status}</span>
                </div>
                <strong className={styles.cardTitle}>{item.title}</strong>
                <p>{item.detail}</p>
                {item.links && (
                  <p className={styles.links}>
                    {item.links.map((l) => <a key={l.href} href={l.href}>{l.label}</a>)}
                  </p>
                )}
              </li>
            ))}
          </ul>
        </li>
      ))}
    </ol>
  )
}
