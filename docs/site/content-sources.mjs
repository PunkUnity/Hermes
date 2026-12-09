export const localDocs = [
  'docs/**/*.{md,mdx}',
  'rust/**/README.md',
  'rust/**/docs/**/*.{md,mdx}',
  'mcpp/**/README.md',
  'mcpp/**/docs/**/*.{md,mdx}',
]

export const companionRoot = 'target/docs-content/companions'

export const remoteSources = [
  {
    id: 'hestia-rs',
    title: 'Hestia-rs',
    repository: 'MrOz59/hestia-rs',
    revision: '684986785952c513c950151fed4cc0f092220e60',
    license: 'GPL-3.0',
    paths: [
      'README.md',
      'docs/ARCHITECTURE.md',
      'docs/FRONTENDS.md',
      'docs/ROADMAP.md',
      'docs/VIDEO.md',
    ],
  },
  {
    id: 'hermes-kms',
    title: 'Hermes-KMS',
    repository: 'MrOz59/Hermes-KMS',
    // Hermes-KMS v0.5.0. Until that tag exists this is the head of the
    // release/0.5.0 branch it will be cut from; use the tagged commit.
    revision: '0791e47818194ffcb8ce844bcb8210f2a374a882',
    license: 'GPL-2.0',
    paths: [
      'README.md',
      'CHANGELOG.md',
      'docs/configfs.md',
      'docs/driver-design.md',
      'docs/hdr-capture.md',
      'docs/installer-contract.md',
      'docs/references.md',
      'docs/compositors.md',
      'docs/releases/v0.4.1.md',
      'docs/releases/v0.5.0.md',
      'docs/roadmap.md',
    ],
  },
]

export function companionPath(source, path) {
  return `${companionRoot}/${source.id}/${path}`
}
