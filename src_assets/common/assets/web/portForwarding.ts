import type { Configuration } from './config-types'

export interface InternetCheck {
  id: 'devices' | 'web_ui' | 'encryption';
  /** Key under `config` for the button, when there is something to do. */
  action?: string;
  level: 'ok' | 'warning' | 'danger';
  /** Key under `config` in the locale files. */
  message: string;
  /** The setting that makes this check pass, when there is one. */
  fix?: { option: string; value: string };
}

/** How many paired devices may connect from the internet. */
export interface DeviceAccess {
  allowed: number;
  total: number;
}

/** Counts from the answer of `/api/clients/list`, or null when it isn't one. */
export function deviceAccess(response: unknown): DeviceAccess | null {
  const answer = response as { status?: unknown; named_certs?: unknown } | null
  if (answer?.status !== true) return null
  const devices = answer.named_certs
  if (!Array.isArray(devices)) return null
  return {
    allowed: devices.filter(device => device?.allow_direct_internet === true).length,
    total: devices.length,
  }
}

/** Ask Hermes how many paired devices may connect from the internet, or null when it doesn't say. */
export async function fetchDeviceAccess(): Promise<DeviceAccess | null> {
  try {
    const response = await fetch('./api/clients/list', { credentials: 'include' })
    return response.ok ? deviceAccess(await response.json()) : null
  } catch {
    return null
  }
}

/** What to look at before the streaming ports are open to the internet. */
export function internetChecks(config: Configuration, devices: DeviceAccess | null): InternetCheck[] {
  const checks: InternetCheck[] = []

  if (devices?.total === 0) {
    checks.push({ id: 'devices', level: 'warning', message: 'internet_devices_unpaired', action: 'internet_pair_device' })
  } else if (devices) {
    checks.push(devices.allowed > 0
      ? { id: 'devices', level: 'ok', message: 'internet_devices_ok', action: 'internet_choose_devices' }
      : { id: 'devices', level: 'warning', message: 'internet_devices_none', action: 'internet_choose_devices' })
  } else {
    checks.push({ id: 'devices', level: 'warning', message: 'internet_devices_unknown', action: 'internet_choose_devices' })
  }

  checks.push(config.origin_web_ui_allowed === 'wan'
    ? { id: 'web_ui', level: 'danger', message: 'internet_web_ui_open', action: 'internet_close_web_ui', fix: { option: 'origin_web_ui_allowed', value: 'lan' } }
    : { id: 'web_ui', level: 'ok', message: 'internet_web_ui_closed' })

  // A number from the defaults, a string from hermes.conf.
  switch (String(config.wan_encryption_mode)) {
    case '0':
      checks.push({ id: 'encryption', level: 'danger', message: 'internet_encryption_off', action: 'internet_encrypt', fix: { option: 'wan_encryption_mode', value: '1' } })
      break
    case '2':
      checks.push({ id: 'encryption', level: 'ok', message: 'internet_encryption_required' })
      break
    default:
      checks.push({ id: 'encryption', level: 'ok', message: 'internet_encryption_on' })
  }
  return checks
}
