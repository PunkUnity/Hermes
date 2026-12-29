<script setup lang="ts">
import type { ClipboardStatus } from '../../../config-types'
import { onMounted, ref } from 'vue'

const clipboardInfo = ref<ClipboardStatus>({})
const clipboardLoading = ref(false)
const clipboardInstalling = ref(false)
const clipboardMessage = ref('')
const clipboardInstallError = ref(false)

const refreshClipboardInfo = async () => {
  clipboardLoading.value = true
  try {
    const response = await fetch('./api/clipboard/status', {credentials: 'include'})
    const result = await response.json()
    if (result.status) {
      clipboardInfo.value = result.clipboardInfo || {}
      if (result.installStatus === 1) {
        clipboardInstalling.value = true
        window.setTimeout(refreshClipboardInfo, 1500)
      } else if (result.installStatus === 2) {
        clipboardInstalling.value = false
        clipboardInstallError.value = false
        clipboardMessage.value = 'Installation completed. Refresh this status after starting Hermes in your Wayland session.'
      } else if (result.installStatus === 3) {
        clipboardInstalling.value = false
        clipboardInstallError.value = true
        clipboardMessage.value = 'Installation failed. Use the manual commands below.'
      }
    }
  } catch (_) {
    clipboardInstallError.value = true
    clipboardMessage.value = 'Unable to read clipboard support status.'
  } finally {
    clipboardLoading.value = false
  }
}

const installClipboard = async () => {
  if (!window.confirm('Install Wayland and X11 clipboard support now? Hermes will ask your system for administrator permission.')) return

  clipboardMessage.value = ''
  clipboardInstallError.value = false
  try {
    const response = await fetch('./api/clipboard/install', {
      method: 'POST',
      credentials: 'include',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({confirm: true}),
    })
    const result = await response.json()
    if (result.status && result.installStatus === 'running') {
      clipboardInstalling.value = true
      clipboardMessage.value = 'Installation is running. Complete the system permission prompt if it appears.'
      window.setTimeout(refreshClipboardInfo, 1500)
    } else {
      clipboardInstallError.value = true
      clipboardMessage.value = result.error || result.message || 'Unable to start installation.'
    }
  } catch (_) {
    clipboardInstallError.value = true
    clipboardMessage.value = 'Unable to start installation.'
  }
}

onMounted(refreshClipboardInfo)
</script>

<template>
  <section>
    <div class="config-heading d-flex align-items-center justify-content-between">
      <h2 class="h5 mb-0">{{ $t('config.section_clipboard') }}</h2>
      <button type="button" class="btn btn-outline-secondary btn-sm" :disabled="clipboardLoading" @click="refreshClipboardInfo" title="Refresh clipboard support status">
        <i class="fa-solid fa-arrows-rotate" :class="{'fa-spin': clipboardLoading}"></i>
      </button>
    </div>
    <dl class="row mb-0 small">
      <dt class="col-sm-4">Status</dt>
      <dd class="col-sm-8">{{ clipboardInfo.available ? 'Ready' : 'Unavailable' }}</dd>
      <dt class="col-sm-4">Diagnostic</dt>
      <dd class="col-sm-8"><code>{{ clipboardInfo.diagnostic || 'checking' }}</code></dd>
    </dl>
    <div v-if="clipboardInfo.diagnostic && !clipboardInfo.available" class="alert alert-warning small mt-3 mb-0">
      <p class="mb-2">Text clipboard sync uses <code>wl-copy</code>/<code>wl-paste</code> on Wayland or <code>xclip</code> on X11.</p>
      <div class="d-flex flex-wrap gap-2 mb-2">
        <button type="button" class="btn btn-warning btn-sm" :disabled="clipboardInstalling" @click="installClipboard">
          <i class="fa-solid fa-download"></i> Install clipboard support
        </button>
      </div>
      <div class="form-text">The installer is fixed to the detected package manager and always asks for system permission. You can instead install it manually:</div>
      <pre class="mb-0 mt-2"><code>{{ clipboardInfo.manualInstall }}</code></pre>
    </div>
    <div v-if="clipboardMessage" class="small mt-2" :class="clipboardInstallError ? 'text-danger' : 'text-success'">{{ clipboardMessage }}</div>
  </section>
</template>
