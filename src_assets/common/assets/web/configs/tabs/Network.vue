<script setup lang="ts">
import type { Configuration } from '../../config-types'
import { computed, ref } from 'vue'
import InternetAccess from './network/InternetAccess.vue'

const props = defineProps<{
  platform: string;
  config: Configuration;
}>()

const defaultPort = 47989

const config = ref(props.config)
const browserStreamingSet = Object.entries(config.value)
  .some(([option, value]) => /^hestia_(browser_)?web/.test(option) && !['', '0', '[]'].includes(String(value ?? '').trim()))
const effectivePort = computed(() => Number(config.value.port ?? defaultPort))
</script>

<template>
  <div id="network" class="config-page">
    <InternetAccess :config="config"></InternetAccess>

    <h2 class="config-heading">{{ $t('config.section_ports') }}</h2>

    <!-- Address family -->
    <div class="mb-3">
      <label for="address_family" class="form-label">{{ $t('config.address_family') }}</label>
      <select id="address_family" class="form-select" v-model="config.address_family">
        <option value="ipv4">{{ $t('config.address_family_ipv4') }}</option>
        <option value="both">{{ $t('config.address_family_both') }}</option>
      </select>
      <div class="form-text">{{ $t('config.address_family_desc') }}</div>
    </div>

    <!-- Port family -->
    <div class="mb-3">
      <label for="port" class="form-label">{{ $t('config.port') }}</label>
      <input type="number" min="1029" max="65514" class="form-control" id="port" :placeholder="String(defaultPort)"
             v-model="config.port" />
      <div class="form-text">{{ $t('config.port_desc') }}</div>
      <!-- Add warning if any port is less than 1024 -->
      <div class="alert alert-danger" v-if="(+effectivePort - 5) < 1024">
        <i class="fa-solid fa-xl fa-triangle-exclamation"></i> {{ $t('config.port_alert_1') }}
      </div>
      <!-- Add warning if any port is above 65535 -->
      <div class="alert alert-danger" v-if="(+effectivePort + 21) > 65535">
        <i class="fa-solid fa-xl fa-triangle-exclamation"></i> {{ $t('config.port_alert_2') }}
      </div>
      <!-- Create a port table for the various ports needed by Hermes -->
      <table class="table">
        <thead>
        <tr>
          <th scope="col">{{ $t('config.port_protocol') }}</th>
          <th scope="col">{{ $t('config.port_port') }}</th>
          <th scope="col">{{ $t('config.port_note') }}</th>
        </tr>
        </thead>
        <tbody>
        <tr>
          <!-- HTTPS -->
          <td>{{ $t('config.port_tcp') }}</td>
          <td>{{+effectivePort - 5}}</td>
          <td></td>
        </tr>
        <tr>
          <!-- HTTP -->
          <td>{{ $t('config.port_tcp') }}</td>
          <td>{{+effectivePort}}</td>
          <td>
            <div class="alert alert-primary" role="alert" v-if="+effectivePort !== defaultPort">
              <i class="fa-solid fa-xl fa-circle-info"></i> {{ $t('config.port_http_port_note') }}
            </div>
          </td>
        </tr>
        <tr>
          <!-- Web UI -->
          <td>{{ $t('config.port_tcp') }}</td>
          <td>{{+effectivePort + 1}}</td>
          <td>{{ $t('config.port_web_ui') }}</td>
        </tr>
        <tr>
          <!-- RTSP -->
          <td>{{ $t('config.port_tcp') }}</td>
          <td>{{+effectivePort + 21}}</td>
          <td></td>
        </tr>
        <tr>
          <!-- Video, Control, Audio, Microphone, Bandwidth test -->
          <td>{{ $t('config.port_udp') }}</td>
          <td>{{+effectivePort + 9}} - {{+effectivePort + 13}}</td>
          <td>{{ $t('config.port_media', { microphone: +effectivePort + 12, bandwidth: +effectivePort + 13 }) }}</td>
        </tr>
        </tbody>
      </table>
      <div class="form-text">{{ $t('config.port_forward_note') }}</div>
    </div>

    <!-- Ping Timeout -->
    <div class="mb-3">
      <label for="ping_timeout" class="form-label">{{ $t('config.ping_timeout') }}</label>
      <input type="text" class="form-control" id="ping_timeout" placeholder="10000" v-model="config.ping_timeout" />
      <div class="form-text">{{ $t('config.ping_timeout_desc') }}</div>
    </div>

    <h2 class="config-heading">{{ $t('config.section_access') }}</h2>

    <!-- Origin Web UI Allowed -->
    <div class="mb-3">
      <label for="origin_web_ui_allowed" class="form-label">{{ $t('config.origin_web_ui_allowed') }}</label>
      <select id="origin_web_ui_allowed" class="form-select" v-model="config.origin_web_ui_allowed">
        <option value="pc">{{ $t('config.origin_web_ui_allowed_pc') }}</option>
        <option value="lan">{{ $t('config.origin_web_ui_allowed_lan') }}</option>
        <option value="wan">{{ $t('config.origin_web_ui_allowed_wan') }}</option>
      </select>
      <div class="form-text">{{ $t('config.origin_web_ui_allowed_desc') }}</div>
      <!-- add warning about exposing web ui to the internet -->
      <div class="alert alert-warning mt-2 mb-0" v-if="config.origin_web_ui_allowed === 'wan'">
        <i class="fa-solid fa-xl fa-triangle-exclamation"></i> {{ $t('config.port_warning') }}
      </div>
    </div>

    <!-- LAN Encryption Mode -->
    <div class="mb-3">
      <label for="lan_encryption_mode" class="form-label">{{ $t('config.lan_encryption_mode') }}</label>
      <select id="lan_encryption_mode" class="form-select" v-model="config.lan_encryption_mode">
        <option value="0">{{ $t('config.lan_encryption_mode_0') }}</option>
        <option value="1">{{ $t('config.lan_encryption_mode_1') }}</option>
        <option value="2">{{ $t('config.lan_encryption_mode_2') }}</option>
      </select>
      <div class="form-text">{{ $t('config.lan_encryption_mode_desc') }}</div>
    </div>

    <!-- WAN Encryption Mode -->
    <div class="mb-3">
      <label for="wan_encryption_mode" class="form-label">{{ $t('config.wan_encryption_mode') }}</label>
      <select id="wan_encryption_mode" class="form-select" v-model="config.wan_encryption_mode">
        <option value="0">{{ $t('config.wan_encryption_mode_0') }}</option>
        <option value="1">{{ $t('config.wan_encryption_mode_1') }}</option>
        <option value="2">{{ $t('config.wan_encryption_mode_2') }}</option>
      </select>
      <div class="form-text">{{ $t('config.wan_encryption_mode_desc') }}</div>
      <div class="alert alert-warning mt-2 mb-0" v-if="String(config.wan_encryption_mode) === '0'">
        <i class="fa-solid fa-xl fa-triangle-exclamation"></i> {{ $t('config.wan_encryption_mode_warning') }}
      </div>
    </div>

    <!-- Experimental, and of no use to most people: closed until something is set. -->
    <details class="config-details" :open="browserStreamingSet">
      <summary><h2>{{ $t('config.section_browser') }}</h2></summary>
      <p class="form-text mb-3">{{ $t('config.section_browser_desc') }}</p>

      <div class="mb-3">
        <label for="hestia_webtransport_port" class="form-label">{{ $t('config.hestia_webtransport_port') }}</label>
        <input id="hestia_webtransport_port" type="number" min="0" max="65535" step="1"
               class="form-control" placeholder="0" v-model="config.hestia_webtransport_port" />
        <div class="form-text">{{ $t('config.hestia_webtransport_port_desc') }}</div>
      </div>

      <div class="mb-3">
        <label for="hestia_browser_webtransport_port" class="form-label">{{ $t('config.hestia_browser_webtransport_port') }}</label>
        <input id="hestia_browser_webtransport_port" type="number" min="0" max="65535" step="1" placeholder="0"
               class="form-control" v-model="config.hestia_browser_webtransport_port" />
        <div class="form-text">{{ $t('config.hestia_browser_webtransport_port_desc') }}</div>
      </div>

      <div class="mb-3">
        <label for="hestia_browser_webtransport_origin" class="form-label">{{ $t('config.hestia_browser_webtransport_origin') }}</label>
        <input id="hestia_browser_webtransport_origin" type="text"
               class="form-control" v-model="config.hestia_browser_webtransport_origin" />
        <div class="form-text">{{ $t('config.hestia_browser_webtransport_origin_desc') }}</div>
      </div>

      <div class="mb-3">
        <label for="hestia_browser_webtransport_keys" class="form-label">{{ $t('config.hestia_browser_webtransport_keys') }}</label>
        <input id="hestia_browser_webtransport_keys" type="text"
               class="form-control" v-model="config.hestia_browser_webtransport_keys" />
        <div class="form-text">{{ $t('config.hestia_browser_webtransport_keys_desc') }}</div>
      </div>

      <div class="mb-3">
        <label for="hestia_browser_websocket_url" class="form-label">{{ $t('config.hestia_browser_websocket_url') }}</label>
        <input id="hestia_browser_websocket_url" type="text"
               class="form-control" v-model="config.hestia_browser_websocket_url" />
        <div class="form-text">{{ $t('config.hestia_browser_websocket_url_desc') }}</div>
      </div>

      <div class="mb-3">
        <label for="hestia_browser_websocket_certificate" class="form-label">{{ $t('config.hestia_browser_websocket_certificate') }}</label>
        <input id="hestia_browser_websocket_certificate" type="text"
               class="form-control" v-model="config.hestia_browser_websocket_certificate" />
        <div class="form-text">{{ $t('config.hestia_browser_websocket_certificate_desc') }}</div>
      </div>

      <div class="mb-3">
        <label for="hestia_browser_websocket_private_key" class="form-label">{{ $t('config.hestia_browser_websocket_private_key') }}</label>
        <input id="hestia_browser_websocket_private_key" type="text"
               class="form-control" v-model="config.hestia_browser_websocket_private_key" />
        <div class="form-text">{{ $t('config.hestia_browser_websocket_private_key_desc') }}</div>
      </div>
    </details>
  </div>
</template>

<style scoped>

</style>
