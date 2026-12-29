/**
 * @file src_assets/common/assets/web/tests/portForwarding.test.ts
 * @brief The checklist shown while UPnP is on, and the notice on the home page.
 */
import { readFileSync } from 'node:fs'
import { join } from 'node:path'

import { describe, expect, it } from 'bun:test'

import { hostWarnings } from '../hostWarnings.ts'
import { deviceAccess, internetChecks } from '../portForwarding.ts'

const defaults = { origin_web_ui_allowed: 'lan', wan_encryption_mode: 1 }
const oneAllowed = { allowed: 1, total: 2 }

/** `id level` for every check. */
const levels = (config: Record<string, unknown>, devices: { allowed: number, total: number } | null) =>
  internetChecks(config, devices).map(check => `${check.id} ${check.level}`)

describe('deviceAccess', () => {
  it('counts the devices allowed in from the internet', () => {
    expect(deviceAccess({ status: true, named_certs: [{ allow_direct_internet: true }, { allow_direct_internet: false }, {}, null] }))
      .toEqual({ allowed: 1, total: 4 })
    expect(deviceAccess({ status: true, named_certs: [] })).toEqual({ allowed: 0, total: 0 })
  })

  it('does not count an answer it cannot read', () => {
    for (const answer of [null, undefined, {}, { status: false }, { status: true, named_certs: '' }]) expect(deviceAccess(answer)).toBeNull()
  })
})

describe('the home page notice', () => {
  const ids = (upnp: unknown, devices: { allowed: number, total: number } | null) =>
    hostWarnings({ platform: 'linux', upnp }, devices).map(warning => warning.id)

  it('shows only while no device can stream through the open ports', () => {
    expect(ids('enabled', { allowed: 0, total: 2 })).toEqual(['upnp-unused'])
    expect(ids('enabled', { allowed: 0, total: 0 })).toEqual(['upnp-unused'])
    expect(ids('enabled', { allowed: 1, total: 2 })).toEqual([])
    expect(ids('enabled', null)).toEqual([])
    expect(ids('disabled', { allowed: 0, total: 2 })).toEqual([])
  })

  it('names an open Web UI first', () => {
    const open = (upnp: string) => hostWarnings({ platform: 'linux', upnp, origin_web_ui_allowed: 'wan' }, { allowed: 0, total: 2 })
      .map(warning => `${warning.id} ${warning.level}`)
    expect(open('enabled')).toEqual(['web-ui-internet danger'])
    expect(open('disabled')).toEqual([])
  })
})

describe('internetChecks', () => {
  it('passes with the default settings and an allowed device', () => {
    expect(levels(defaults, oneAllowed)).toEqual(['devices ok', 'web_ui ok', 'encryption ok'])
  })

  it('says when no device can connect from outside', () => {
    expect(levels(defaults, { allowed: 0, total: 2 })[0]).toBe('devices warning')
    expect(levels(defaults, null)[0]).toBe('devices warning')
    expect(internetChecks(defaults, { allowed: 0, total: 0 })[0]?.message).toBe('internet_devices_unpaired')
  })

  it('names an open Web UI and unencrypted video, and its fixes work', () => {
    for (const wan_encryption_mode of [0, '0']) {
      const config: Record<string, unknown> = { origin_web_ui_allowed: 'wan', wan_encryption_mode }
      expect(levels(config, oneAllowed)).toEqual(['devices ok', 'web_ui danger', 'encryption danger'])
      for (const { fix } of internetChecks(config, oneAllowed)) if (fix) config[fix.option] = fix.value
      expect(levels(config, oneAllowed)).toEqual(['devices ok', 'web_ui ok', 'encryption ok'])
    }
  })

  it('has an English text for everything it says', () => {
    const { config: english } = JSON.parse(readFileSync(join(import.meta.dirname, '../public/assets/locale/en.json'), 'utf8'))
    for (const origin_web_ui_allowed of ['pc', 'lan', 'wan']) {
      for (const wan_encryption_mode of [0, 1, 2]) {
        for (const devices of [null, { allowed: 0, total: 0 }, { allowed: 0, total: 1 }, oneAllowed]) {
          for (const check of internetChecks({ origin_web_ui_allowed, wan_encryption_mode }, devices)) {
            expect(english[check.message]).toBeTruthy()
            if (check.action) expect(english[check.action]).toBeTruthy()
            if (check.level !== 'ok') expect(check.action).toBeTruthy()
          }
        }
      }
    }
  })
})
