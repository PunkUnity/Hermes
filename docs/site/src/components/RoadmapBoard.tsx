import styles from './RoadmapBoard.module.css'

type Link = { label: string, href: string }
type Area = 'Hermes' | 'Hestia RS' | 'Hermes-KMS'
type Item = { title: string, area: Area, detail?: string, links?: Link[] }
type Column = { title: string, summary: string, items: Item[] }

const repos: Record<string, string> = {
  hermes: 'MrOz59/Hermes',
  hestia: 'MrOz59/hestia-rs',
  kms: 'MrOz59/Hermes-KMS',
}
const link = (repo: keyof typeof repos, n: number, kind: 'issues' | 'pull' = 'issues'): Link => ({
  label: repo === 'hermes' ? `#${n}` : `${repo === 'hestia' ? 'hestia-rs' : 'KMS'} #${n}`,
  href: `https://github.com/${repos[repo]}/${kind}/${n}`,
})

/**
 * Roadmap lanes. Nothing here is built yet; shipped features live on the Hermes status page.
 * Edit the text here; the page only renders it.
 */
export const lanes: Column[] = [
  {
    title: 'Now',
    summary: 'Fixing and finishing what is already in people’s hands.',
    items: [
      {
        title: 'Streams that always start',
        area: 'Hermes',
        detail: 'Clear up the remaining cases where a stream waits for its first frame, lags at high bitrates in HDR, or falls back without saying why.',
        links: [link('hermes', 210), link('hermes', 56)],
      },
      {
        title: 'Hermes and Hermes-KMS as one install',
        area: 'Hermes-KMS',
        detail: 'Detect the driver, check versions match, explain what works without it, and make setup a single step.',
        links: [link('hermes', 44)],
      },
      {
        title: 'Steam Deck, SteamOS and image-based distros',
        area: 'Hermes',
        detail: 'Validate and document setups where the system image is read-only.',
        links: [link('hermes', 2)],
      },
      {
        title: 'Remote play, made simple',
        area: 'Hermes',
        detail: 'Finish dual-stack IPv6, per-device approval for direct internet connections, and a plain guide to ports and router setup.',
        links: [link('hermes', 195), link('hermes', 222, 'pull')],
      },
    ],
  },
  {
    title: 'Next',
    summary: 'Proven ideas that fit Hermes and are worth the work.',
    items: [
      {
        title: 'Native KWin capture',
        area: 'Hermes',
        detail: 'Your KDE desktop already streams through KMS capture. Use KWin itself for it too, as Hermes already does for the sessions it creates.',
      },
      {
        title: 'Bitrate that follows the network',
        area: 'Hermes',
        detail: 'Hermes already tunes error correction to packet loss. Add the same for bitrate, so Wi-Fi and mobile streams degrade gently instead of stuttering.',
      },
      {
        title: 'Smoother frames on the client',
        area: 'Hestia RS',
        detail: 'Pace frames to the display and recover audio from lost packets. Video loss is already reported to the host.',
      },
      {
        title: 'Full input on Hestia RS',
        area: 'Hestia RS',
        detail: 'Microphone, controller gyro and touchpads, and mouse capture for games that lock the pointer.',
      },
      {
        title: 'NVIDIA without the extra copy',
        area: 'Hermes-KMS',
        detail: 'Hand frames straight to the encoder on NVIDIA, as already happens on AMD and Intel.',
        links: [link('hermes', 66, 'pull'), link('kms', 15, 'pull')],
      },
    ],
  },
  {
    title: 'Later',
    summary: 'Bigger pieces that build on the work above.',
    items: [
      {
        title: 'Vulkan Video encoding',
        area: 'Hermes',
        detail: 'A modern encoder path for H.264, HEVC and AV1 next to the existing VA-API and NVENC ones.',
      },
      {
        title: 'More desktops',
        area: 'Hermes',
        detail: 'Capture an existing desktop through the portal on GNOME and other compositors. GNOME virtual displays already work.',
      },
      {
        title: 'Several displays at once',
        area: 'Hermes-KMS',
        detail: 'Multi-output is already an experimental option. Next: validate it on real hardware and make it dependable.',
        links: [link('hermes', 10)],
      },
      {
        title: 'Hestia RS on more devices',
        area: 'Hestia RS',
        detail: 'A polished Linux desktop client first, then Windows, macOS and iOS.',
      },
    ],
  },
  {
    title: 'Exploring',
    summary: 'Research. Promising, not promised.',
    items: [
      {
        title: 'PyroWave for wired LAN',
        area: 'Hermes',
        detail: 'Near-zero encode time at very high bitrates. It needs fair benchmarks before it becomes more than an option.',
        links: [link('hermes', 53)],
      },
      {
        title: 'A next-generation transport',
        area: 'Hestia RS',
        detail: 'QUIC-based streaming with modern congestion control, keeping GameStream as the fallback.',
        links: [link('hestia', 33)],
      },
      {
        title: 'Internet play without a VPN',
        area: 'Hermes',
        detail: 'Find and connect to your host from anywhere, with a relay you run yourself as the fallback.',
      },
      {
        title: 'Play in a browser',
        area: 'Hestia RS',
        detail: 'A client that needs nothing installed.',
      },
    ],
  },
]

export default function RoadmapBoard({ columns = lanes }: { columns?: Column[] }) {
  return (
    <ol className={styles.board} aria-label="Roadmap lanes, soonest first">
      {columns.map((column, index) => (
        <li key={column.title} className={styles.column}>
          <div className={styles.header}>
            <span className={styles.step} aria-hidden="true">{index + 1}</span>
            <div>
              <h3 className={styles.title}>{column.title}</h3>
              <p className={styles.summary}>{column.summary}</p>
            </div>
          </div>
          <ul className={styles.items}>
            {column.items.map((item) => (
              <li key={item.title} className={styles.card}>
                <span className={styles.area}>{item.area}</span>
                <strong className={styles.cardTitle}>{item.title}</strong>
                {item.detail && <p className={styles.detail}>{item.detail}</p>}
                {item.links && item.links.length > 0 && (
                  <p className={styles.links}>
                    {item.links.map((l) => (
                      <a key={l.href} className={styles.pill} href={l.href}>{l.label}</a>
                    ))}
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
