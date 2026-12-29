import { describe, expect, it } from 'bun:test'

import { isDisplayMode } from '../configValues.ts'

describe('isDisplayMode', () => {
  it.each(['1920x1080x60', '1920x1080x59.94'])('accepts %s', mode => {
    expect(isDisplayMode(mode)).toBe(true)
  })

  it.each(['', '1920x1080', '1920x1080x', '1920x1080x60.', '1920x1080x60 Hz'])('refuses %p', mode => {
    expect(isDisplayMode(mode)).toBe(false)
  })
})
