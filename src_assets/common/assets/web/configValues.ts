/** Whether a display mode is WIDTHxHEIGHTxFPS. The rate may have decimals, such as 59.94. */
export function isDisplayMode(value: string): boolean {
  return /^\d+x\d+x\d+(\.\d+)?$/.test(value)
}

/** Whether an on/off option is on. Hermes sends the text of hermes.conf, so "disabled" arrives as a string. */
export function configFlagEnabled(value: unknown): boolean {
  if (value === true || value === 1) return true
  return ['true', '1', 'enabled', 'enable', 'yes', 'on'].includes(`${value}`.toLowerCase().trim())
}
