<script setup lang="ts">
import type { Configuration } from '../../../config-types'
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import Checkbox from '../../../Checkbox.vue'
import { configFlagEnabled } from '../../../configValues'
import { hermesDocs } from '../../../links'
import { fetchDeviceAccess, internetChecks } from '../../../portForwarding'
import type { DeviceAccess } from '../../../portForwarding'

const props = defineProps<{ config: Configuration }>()

const config = ref(props.config)
const devices = ref<DeviceAccess | null>(null)
const loadingDevices = ref(true)

const enabled = computed(() => configFlagEnabled(config.value.upnp))
const checks = computed(() => internetChecks(config.value, devices.value)
  .filter(check => check.id !== 'devices' || !loadingDevices.value))

const icons = { ok: 'fa-circle-check', warning: 'fa-circle-exclamation', danger: 'fa-triangle-exclamation' }

const checklist = ref<HTMLElement | null>(null)

async function refreshDevices() {
  devices.value = await fetchDeviceAccess()
  loadingDevices.value = false
}

function applyFix(fix: { option: string; value: string }) {
  config.value[fix.option] = fix.value
  // The button is gone once its check passes: keep the keyboard focus in the list.
  checklist.value?.focus()
}

// Device Management opens in its own tab, so nothing unsaved here is lost. Look again on the way back.
onMounted(() => {
  void refreshDevices()
  window.addEventListener('focus', refreshDevices)
})
onBeforeUnmount(() => window.removeEventListener('focus', refreshDevices))
</script>

<template>
  <section class="internet-access mb-4" aria-labelledby="internet-access-title">
    <h2 id="internet-access-title" class="h5 mb-3">{{ $t('config.internet_title') }}</h2>

    <Checkbox id="upnp" locale-prefix="config" v-model="config.upnp" default="false"></Checkbox>

    <ul v-if="enabled" ref="checklist" class="internet-checks" tabindex="-1" aria-live="polite" :aria-label="$t('config.internet_checks')">
      <li v-for="check in checks" :key="check.id" class="internet-check">
        <i class="fa-solid fa-fw" :class="[icons[check.level], `internet-${check.level}`]" aria-hidden="true"></i>
        <span class="internet-check-text">{{ $t(`config.${check.message}`, { allowed: devices?.allowed ?? 0, total: devices?.total ?? 0 }) }}</span>
        <button v-if="check.fix" type="button" class="btn btn-sm btn-primary" @click="applyFix(check.fix)">
          {{ $t(`config.${check.action}`) }}
        </button>
        <a v-else-if="check.action" class="btn btn-sm" :class="check.level === 'ok' ? 'btn-outline-primary' : 'btn-primary'" href="./pin" target="_blank" rel="noopener noreferrer">
          {{ $t(`config.${check.action}`) }}
        </a>
      </li>
    </ul>

    <p class="internet-access-note">{{ $t('config.internet_note_save') }}</p>
    <p class="internet-access-note">
      {{ $t(enabled ? 'config.internet_note_open' : 'config.internet_note_closed') }}
      <a :href="hermesDocs.internetStreaming" target="_blank" rel="noopener noreferrer">{{ $t('config.internet_guide') }}</a>
    </p>
  </section>
</template>

<style scoped>
.internet-access {
  padding: 1rem 1.15rem;
  border: 1px solid var(--bs-border-color);
  border-radius: var(--hermes-panel-radius);
}

.internet-checks {
  margin: 1rem 0 0;
  padding: 0;
  list-style: none;
}

.internet-checks:focus {
  outline: 0;
}

.internet-check {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: .5rem .75rem;
  min-height: 3rem;
  padding: .5rem 0;
  border-top: 1px solid var(--bs-border-color);
}

.internet-check-text {
  flex: 1 1 0;
}

@media (max-width: 575.98px) {
  .internet-check .btn {
    /* Below the text, not below the icon. */
    margin-left: 2rem;
  }

  .internet-check-text {
    flex-basis: calc(100% - 2.25rem);
  }
}

.internet-ok {
  color: var(--bs-success-text-emphasis);
}

.internet-warning {
  color: var(--bs-warning-text-emphasis);
}

.internet-danger {
  color: var(--bs-danger-text-emphasis);
}

.internet-access-note {
  margin: .85rem 0 0;
  color: var(--bs-secondary-color);
  font-size: .875rem;
}
</style>
