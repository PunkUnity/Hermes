import styles from './RoadmapHero.module.css'

type Card = { label: string, detail: string, href: string }

const links: Card[] = [
  { label: 'Documentation', detail: 'Install, configure and troubleshoot', href: 'https://mroz59.github.io/Hermes/' },
  { label: 'Roadmap discussion', detail: 'Issue #57: weigh in on priorities', href: 'https://github.com/MrOz59/Hermes/issues/57' },
  { label: 'Hermes', detail: 'The Linux streaming host', href: 'https://github.com/MrOz59/Hermes' },
  { label: 'Hestia RS', detail: 'The Rust client for Linux and Android', href: 'https://github.com/MrOz59/hestia-rs' },
  { label: 'Hermes-KMS', detail: 'The zero-copy virtual display driver', href: 'https://github.com/MrOz59/Hermes-KMS' },
  { label: 'Hestia for Android', detail: 'The Java Android client', href: 'https://github.com/MrOz59/hestia-android' },
]

export function RoadmapLinks() {
  return (
    <nav className={styles.links} aria-label="Project links">
      {links.map((l) => (
        <a key={l.href} className={styles.link} href={l.href}>
          <strong>{l.label}</strong>
          <span>{l.detail}</span>
        </a>
      ))}
    </nav>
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

type Fact = { value: string, label: string }

export function Glance({ facts }: { facts: Fact[] }) {
  return (
    <dl className={styles.glance}>
      {facts.map((f) => (
        <div key={f.label} className={styles.fact}>
          <dt>{f.label}</dt>
          <dd>{f.value}</dd>
        </div>
      ))}
    </dl>
  )
}
