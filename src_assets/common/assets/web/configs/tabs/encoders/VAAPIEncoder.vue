<script setup lang="ts">
import type { Configuration } from '../../../config-types'
import { ref } from 'vue'
import Checkbox from "../../../Checkbox.vue";

const props = defineProps<{
  platform: string;
  config: Configuration;
}>()

const config = ref(props.config)
</script>

<template>
  <div id="vaapi-encoder" class="config-page">
    <!-- Strict RC Buffer -->
    <div class="mb-3">
      <label for="vaapi_strict_rc_buffer" class="form-label">{{ $t('config.vaapi_strict_rc_buffer') }}</label>
      <select id="vaapi_strict_rc_buffer" class="form-select" v-model="config.vaapi_strict_rc_buffer">
        <option value="auto">{{ $t('_common.auto') }}</option>
        <option value="enabled">{{ $t('_common.enabled') }}</option>
        <option value="disabled">{{ $t('_common.disabled') }}</option>
      </select>
      <div class="form-text">{{ $t('config.vaapi_strict_rc_buffer_desc') }}</div>
    </div>
    <!-- Rolling intra refresh -->
    <Checkbox class="mb-3"
              id="vaapi_intra_refresh"
              locale-prefix="config"
              v-model="config.vaapi_intra_refresh"
              default="true"
    ></Checkbox>
  </div>
</template>

<style scoped>

</style>
