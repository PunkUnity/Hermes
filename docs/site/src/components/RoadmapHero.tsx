import type {ReactNode} from 'react'
import styles from './RoadmapHero.module.css'

const links = [
  { label: 'Documentation', href: 'https://mroz59.github.io/Hermes/' },
  { label: 'Roadmap discussion #57', href: 'https://github.com/MrOz59/Hermes/issues/57' },
  { label: 'Hermes', href: 'https://github.com/MrOz59/Hermes' },
  { label: 'Hestia RS', href: 'https://github.com/MrOz59/hestia-rs' },
  { label: 'Hermes-KMS', href: 'https://github.com/MrOz59/Hermes-KMS' },
  { label: 'Hestia for Android', href: 'https://github.com/MrOz59/hestia-android' },
]

export function RoadmapLinks() {
  return (
    <nav className={styles.links} aria-label="Project links">
      {links.map((l) => <a key={l.href} href={l.href}>{l.label}</a>)}
    </nav>
  )
}

type Theme = { title: string, why: string, items: string[] }

const themes: Theme[] = [
  {
    title: 'Every stream just works',
    why: 'Reliability comes first. Streams start quickly, stay smooth at high bitrates, and every fallback explains itself.',
    items: ['First-frame and HDR fixes', 'One install with Hermes-KMS', 'Steam Deck and image-based distros', 'Login-screen streaming'],
  },
  {
    title: 'Smooth on any network',
    why: 'Wi-Fi, mobile and internet play should soften for a moment, never stutter or drop.',
    items: ['Bitrate that follows the network', 'Client-drawn cursor', 'Frame pacing and audio recovery', 'Resolution changes mid-stream'],
  },
  {
    title: 'One stack, every screen',
    why: 'Zero-copy capture everywhere, and a client on every device you own.',
    items: ['Hermes-KMS validated by default', 'NVIDIA without the extra copy', 'Native KWin capture', 'Hestia RS on more platforms'],
  },
]

export function Themes() {
  return (
    <ol className={styles.themes} aria-label="Themes for the coming releases">
      {themes.map((t, i) => (
        <li key={t.title} className={styles.theme}>
          <span className={styles.themeNum} aria-hidden="true">{String(i + 1).padStart(2, '0')}</span>
          <h3>{t.title}</h3>
          <p>{t.why}</p>
          <ul>{t.items.map((x) => <li key={x}>{x}</li>)}</ul>
        </li>
      ))}
    </ol>
  )
}

const order = [
  ['Reliability', 'What exists works every time'],
  ['Compatibility', 'More distros, desktops and GPUs'],
  ['Installation', 'Fewer steps, clearer errors'],
  ['Capture architecture', 'Clean foundations'],
  ['Experience', 'Settings, diagnostics, polish'],
  ['Advanced features', 'Bigger capabilities'],
  ['Experimental', 'Research and prototypes'],
]

export function PriorityOrder() {
  return (
    <ol className={styles.order} aria-label="Priority order, highest first">
      {order.map(([title, detail], i) => (
        <li key={title} className={styles.step}>
          <span className={styles.num} aria-hidden="true">{i + 1}</span>
          <strong>{title}</strong>
          <span>{detail}</span>
        </li>
      ))}
    </ol>
  )
}

export function Lead({ children }: { children: ReactNode }) {
  return <p className={styles.lead}>{children}</p>
}
