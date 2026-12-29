<script lang="ts">
import { defineComponent } from 'vue'
import Navbar from './Navbar.vue'
import Checkbox from './Checkbox.vue'
import { isDisplayMode } from './configValues'
import { hermesDocs } from './links'

interface HostAddress {
  hostAddr: string;
  hostPort: string | number;
}

interface ClientCommand {
  cmd: string;
  elevated: string | boolean;
}

interface SavedClient {
  name: string;
  uuid: string;
  display_mode: string;
  perm: number | string;
  connected: boolean;
  do?: ClientCommand[];
  undo?: ClientCommand[];
  allow_client_commands: boolean;
  always_use_virtual_display: boolean;
  allow_direct_internet?: boolean;
  enable_legacy_ordering: boolean;
}

interface Client extends Omit<SavedClient, 'perm'> {
  perm: number;
  editing: boolean;
  editPerm: number;
  editName: string;
  editDisplayMode: string;
  editAllowClientCommands: boolean;
  editAlwaysUseVirtualDisplay: boolean;
  editAllowDirectInternet: boolean;
  editEnableLegacyOrdering: boolean;
  edit_do: ClientCommand[];
  edit_undo: ClientCommand[];
}

interface RunningSession {
  id: number;
  uuid: string;
  client_name: string;
  app_name: string;
  running: boolean;
  streaming: boolean;
  profile: string;
  compositor: string;
  seat: string;
  account_user?: string;
  account_uid?: number;
  uptime_seconds: number;
}

declare const QRCode: new (container: HTMLElement) => {
  clear(): void;
  makeCode(url: string): void;
};

let resetOTPTimeout: number | undefined;
const qrContainer = document.createElement('div');
qrContainer.className = "mb-2 p-2 bg-white"
const qrCode = new QRCode(qrContainer);

const updateQR = (url: string) => {
  qrCode.clear()
  qrCode.makeCode(url)

  const refContainer = document.querySelector('#qrRef');
  if (refContainer) refContainer.appendChild(qrContainer);
}

function readHostCache(): HostAddress | null {
  const saved = sessionStorage.getItem('hostInfo');
  if (!saved) return null;
  try {
    const parsed: Partial<HostAddress> | null = JSON.parse(saved);
    if (typeof parsed?.hostAddr === 'string' && (typeof parsed.hostPort === 'string' || typeof parsed.hostPort === 'number')) {
      return { hostAddr: parsed.hostAddr, hostPort: parsed.hostPort };
    }
  } catch (error) {
    console.warn('Could not read the saved host address', error);
  }
  return null;
}

let hostInfoCache = readHostCache();
let hostManuallySet = false;

if (hostInfoCache) hostManuallySet = true;

const saveHostCache = ({hostAddr, hostPort}: HostAddress, manual = false) => {
  hostInfoCache = {hostAddr, hostPort}
  if (manual) {
    sessionStorage.setItem('hostInfo', JSON.stringify(hostInfoCache))
    hostManuallySet = true;
  }
}

/**
 * Permissions:
 enum class PERM: uint32_t {
    _reserved        = 1,

    _input           = _reserved << 8,   // Input permission group
    input_controller = _input << 0,      // Allow controller input
    input_touch      = _input << 1,      // Allow touch input
    input_pen        = _input << 2,      // Allow pen input
    input_mouse      = _input << 3,      // Allow mouse input
    input_kbd        = _input << 4,      // Allow keyboard input
    _all_inputs      = input_controller | input_touch | input_pen | input_mouse | input_kbd,

    _operation       = _input << 8,      // Operation permission group
    clipboard_set    = _operation << 0,  // Allow set clipboard from client
    clipboard_read   = _operation << 1,  // Allow read clipboard from host
    file_upload      = _operation << 2,  // Allow upload files to host
    file_dwnload     = _operation << 3,  // Allow download files from host
    server_cmd       = _operation << 4,  // Allow execute server cmd
    _all_opeiations  = clipboard_set | clipboard_read | file_upload | file_dwnload | server_cmd,

    _action          = _operation << 8,  // Action permission group
    list             = _action << 0,     // Allow list apps
    view             = _action << 1,     // Allow view streams
    launch           = _action << 2,     // Allow launch apps
    _allow_view      = view | launch,    // Launch contains view permission
    _all_actions     = list | view | launch,

    _default         = view | list,      // Default permissions for new clients
    _no              = 0,                // No permissions are granted
    _all             = _all_inputs | _all_opeiations | _all_actions, // All current permissions
  };
*/

const permissionMapping = {
  // Input permission group
  input_controller: 0x00000100,
  input_touch: 0x00000200,
  input_pen: 0x00000400,
  input_mouse: 0x00000800,
  input_kbd: 0x00001000,
  _all_inputs: 0x00001F00,

  // Operation permission group
  clipboard_set: 0x00010000,
  clipboard_read: 0x00020000,
  file_upload: 0x00040000,
  file_dwnload: 0x00080000,
  server_cmd: 0x00100000,
  _all_operations: 0x001F0000,

  // Action permission group
  list: 0x01000000,
  view: 0x02000000,
  launch: 0x04000000,
  _allow_view: 0x06000000,
  _all_actions: 0x07000000,

  // Special permissions
  _default: 0x03000000,
  _no: 0x00000000,
  _all: 0x071F1F00
};

type Permission = keyof typeof permissionMapping;

const permissionGroups = [
  { name: 'Action', label: 'pin.group_apps', permissions: [
    {
      name: 'list',
      suppressed_by: ['view', 'launch']
    }, {
      name: 'view',
      suppressed_by: ['launch']
    }, {
      name: 'launch',
      suppressed_by: []
    }
  ] },
  { name: 'Operation', label: 'pin.group_pc', permissions: [
    {
      name: 'clipboard_set',
      suppressed_by: []
    },
    {
      name: 'clipboard_read',
      suppressed_by: []
    },
    {
      name: 'server_cmd',
      suppressed_by: []
    }
  ] },
  { name: 'Input', label: 'pin.group_input', permissions: [
    {
      name: 'input_controller',
      suppressed_by: []
    }, {
      name: 'input_touch',
      suppressed_by: []
    }, {
      name: 'input_pen',
      suppressed_by: []
    }, {
      name: 'input_mouse',
      suppressed_by: []
    }, {
      name: 'input_kbd',
      suppressed_by: []
    }
  ] },
] satisfies { name: string; label: string; permissions: { name: Permission; suppressed_by: Permission[] }[] }[];

let currentEditingClient: Client | null = null;

// An empty override means that the client chooses the mode.
function isValidModeOverride(mode: string) {
  const value = mode.trim();
  return !value || isDisplayMode(value);
}

/** A pairing request waiting for a PIN, from /api/pin/pending. */
interface PendingPair {
  id: string;
  name: string;
  address: string;
}

let pendingPairsTimer: number | undefined;
// The request that got its PIN: a poll sent before that still lists it.
let answeredPairId = '';

const data = () => {
  return {
    hermesDocs,
    platform: '',
    editingHost: false,
    // Most devices show a PIN; #OTP opens the one-time code instead.
    currentTab: location.hash === '#OTP' ? '#OTP' : '#PIN',
    pin: '',
    pinName: '',
    pendingPairs: [] as PendingPair[],
    pendingPairId: '',
    // Off once the chosen request disappears, until a PIN is sent: a request
    // taking its place may be anyone's on the network, so it is never chosen
    // for the user.
    pendingPairAutoPick: true,
    // The page chose the request, not the user.
    pendingPairPicked: false,
    pairSending: false,
    pairStatus: null as 'pending' | 'failure' | null,
    otp: '',
    passphrase: '',
    otpMessage: '',
    otpStatus: 'warning',
    deviceName: '',
    hostAddr: '',
    hostPort: '' as HostAddress['hostPort'],
    hostName: '',
    permissionGroups,
    clientCommandGroups: ['do', 'undo'] as const,
    clients: [] as Client[],
    sessions: [] as RunningSession[],
    sessionsSupported: false,
    endingSession: null as string | null,
    sessionTimer: undefined as number | undefined,
    showApplyMessage: false,
    unpairAllPressed: false,
    unpairAllStatus: null as boolean | null
  }
}

const cmdTpl: ClientCommand = {
  cmd: '',
  elevated: 'false'
}

export default defineComponent({
  components: {
    Navbar,
    Checkbox
  },
  data,
  computed: {
    deepLink() {
      return encodeURI(`art://${this.hostAddr}:${this.hostPort}?pin=${this.otp}&passphrase=${this.passphrase}&name=${this.hostName}`);
    },
    canSaveHost() {
      return !!(this.hostAddr && this.hostPort);
    },
    pairHeading() {
      if (this.pendingPairs.length === 0) {
        return this.$t('pin.pair_title');
      }
      return this.pendingPairs.length === 1
        ? this.$t('pin.pair_request', { name: this.pendingPairs[0].name || this.$t('pin.unpair_single_unknown') })
        : this.$t('pin.pending_choose');
    }
  },
  created() {
    this.refreshClients();
    this.refreshSessions();
  },
  mounted() {
    // A session's state and its uptime both move without anybody touching
    // this page, so the list refreshes itself rather than going stale behind
    // a reload the reader has no reason to think they need.
    this.sessionTimer = window.setInterval(() => this.refreshSessions(), 5000);
    // A request appears when the device starts pairing; the PIN is sent for
    // the one the user picks, so the list has to be current.
    this.refreshPendingPairs();
    pendingPairsTimer = window.setInterval(() => this.refreshPendingPairs(), 2000);
  },
  beforeUnmount() {
    clearInterval(this.sessionTimer);
    clearInterval(pendingPairsTimer);
  },
  methods: {
    switchTab(currentTab: string) {
      location.hash = currentTab;
      const clients = this.clients;
      Object.assign(this, data(), { pairSending: this.pairSending, clients });
      hostInfoCache = null;
      clearTimeout(resetOTPTimeout);
    },
    editHost() {
      this.editingHost = !this.editingHost;
      Object.assign(this, hostInfoCache);
    },
    saveHost() {
      if (!this.canSaveHost) return;
      updateQR(this.deepLink);
      this.editingHost = false;
      saveHostCache(this, true);
    },
    async refreshPendingPairs(): Promise<void> {
      let requests: PendingPair[];
      try {
        const response = await fetch("./api/pin/pending", { credentials: 'include' });
        if (!response.ok) {
          return;
        }
        const result: { requests?: PendingPair[] } = await response.json();
        requests = (result.requests ?? []).filter(request => request.id !== answeredPairId);
      } catch {
        // A failed poll is not the request going away; the next one decides.
        return;
      }
      const known = this.pendingPairs.map(request => request.id);
      const arrived = requests.some(request => !known.includes(request.id));
      this.pendingPairs = requests;
      if (arrived) {
        // The last result belongs to another device.
        this.pairStatus = null;
        // The page chose the only request there was; now the user has to.
        if (this.pendingPairPicked && requests.length > 1) {
          this.pendingPairId = '';
          this.pendingPairAutoPick = false;
        }
      }
      if (!requests.some(request => request.id === this.pendingPairId)) {
        if (this.pendingPairId) {
          this.pendingPairAutoPick = false;
        }
        // Choose for the user only when there is nothing to choose between.
        this.pendingPairId = this.pendingPairAutoPick && requests.length === 1 ? requests[0].id : '';
        this.pendingPairPicked = this.pendingPairId !== '';
      }
    },
    async registerDevice(): Promise<void> {
      if (this.pairSending) {
        return;
      }
      this.pairStatus = null;
      // The choice may change while this is on its way.
      const requestId = this.pendingPairId;
      if (!requestId) {
        this.pairStatus = 'failure';
        return;
      }
      this.pairSending = true;
      try {
        const response = await fetch("./api/pin", {
          credentials: 'include',
          headers: { 'Content-Type': 'application/json' },
          method: 'POST',
          body: JSON.stringify({ pin: this.pin, name: this.pinName, request_id: requestId }),
        });
        const result: { status?: boolean } = await response.json();
        if (result.status !== true) {
          this.pairStatus = 'failure';
          return;
        }
        // Status is delivery to the paired handshake, not confirmation that
        // the client completed its cryptographic challenge.
        this.pairStatus = 'pending';
        this.pin = '';
        this.pinName = '';
        answeredPairId = requestId;
        this.pendingPairs = this.pendingPairs.filter(request => request.id !== requestId);
        // That request is done; the next device to pair may be chosen for the user again.
        if (this.pendingPairId === requestId) {
          this.pendingPairId = '';
        }
        this.pendingPairAutoPick = true;
        window.setTimeout(() => this.refreshClients(), 1000);
      } catch {
        this.pairStatus = 'failure';
      } finally {
        this.pairSending = false;
      }
    },
    requestOTP() {
      if (this.editingHost) return;

      fetch("./api/otp", {
        credentials: 'include',
        headers: {
          'Content-Type': 'application/json'
        },
        method: 'POST',
        body: JSON.stringify({ passphrase: this.passphrase, deviceName: this.deviceName })
      })
      .then(resp => resp.json())
      .then(resp => {
        if (!resp.status) {
          this.otpMessage = resp.message
          this.otpStatus = 'danger'
          return
        }

        this.otp = resp.otp
        this.hostName = resp.name
        this.otpStatus = 'success'
        this.otpMessage = this.$t('pin.otp_success')

        const isLocalHost = ['localhost', '127.0.0.1', '[::1]'].indexOf(location.hostname) >= 0

        if (hostManuallySet) {
          Object.assign(this, hostInfoCache);
        } else {
          this.hostAddr = resp.ip
          this.hostPort = parseInt(location.port, 10) - 1

          if (!isLocalHost) {
            this.hostAddr = location.hostname
          }

          saveHostCache(this);
        }

        if (this.hostAddr) {
          updateQR(this.deepLink);

          clearTimeout(resetOTPTimeout)
          resetOTPTimeout = window.setTimeout(() => {
            const clients = this.clients;
            Object.assign(this, data(), {
              pairSending: this.pairSending,
              clients,
              otp: this.$t('pin.otp_expired'),
              otpMessage: this.$t('pin.otp_expired_msg')
            })
            resetOTPTimeout = undefined
          }, 3 * 60 * 1000)

          if (!isLocalHost) {
            setTimeout(() => {
              if (window.confirm(this.$t('pin.otp_pair_now'))) {
                window.open(this.deepLink);
              }
            }, 0)
          }
        }
      })
    },
    clickedApplyBanner() {
      this.showApplyMessage = false;
    },
    addCmd(arr: ClientCommand[], idx: number) {
      const newCmd = Object.assign({}, cmdTpl);
      if (idx < 0) {
        arr.push(newCmd);
      } else {
        arr.splice(idx + 1, 0, newCmd);
      }
    },
    removeCmd(arr: ClientCommand[], idx: number) {
      arr.splice(idx, 1);
    },
    editClient(client: Client) {
      if (currentEditingClient) {
        this.cancelEdit(currentEditingClient);
      }
      client.editing = true;
      client.editPerm = client.perm;
      client.editName = client.name;
      client.editAllowClientCommands = client.allow_client_commands;
      client.editEnableLegacyOrdering = client.enable_legacy_ordering;
      client.editAlwaysUseVirtualDisplay = client.always_use_virtual_display;
      client.editAllowDirectInternet = client.allow_direct_internet ?? false;
      client.editDisplayMode = client.display_mode;
      client.edit_do = JSON.parse(JSON.stringify(client.do || []));
      client.edit_undo = JSON.parse(JSON.stringify(client.undo || []));
      currentEditingClient = client;

      console.log(client.do, client.undo)
    },
    cancelEdit(client: Client) {
      currentEditingClient = null;
      client.editing = false;
      client.editPerm = client.perm;
      client.editName = client.name;
      client.editDisplayMode = client.display_mode;
      client.editAllowClientCommands = client.allow_client_commands;
      client.editEnableLegacyOrdering = client.enable_legacy_ordering;
      client.editAlwaysUseVirtualDisplay = client.always_use_virtual_display;
      client.editAllowDirectInternet = client.allow_direct_internet ?? false;
    },
    saveClient(client: Client) {
      // Keep the editor open, so the value can be corrected.
      if (!isValidModeOverride(client.editDisplayMode)) {
        alert(this.$t('pin.display_mode_override_error'));
        return;
      }
      client.editing = false;
      currentEditingClient = null;
      const editedClient = {
        uuid: client.uuid,
        name: client.editName,
        display_mode: client.editDisplayMode.trim(),
        allow_client_commands: client.editAllowClientCommands,
        enable_legacy_ordering: client.editEnableLegacyOrdering,
        always_use_virtual_display: client.editAlwaysUseVirtualDisplay,
        allow_direct_internet: client.editAllowDirectInternet,
        perm: client.editPerm & permissionMapping._all,
        do: client.edit_do.reduce<ClientCommand[]>((filtered, {cmd: _cmd, elevated}) => {
          const cmd = _cmd.trim()
          if (cmd) {
            filtered.push({
              cmd,
              elevated
            })
          }
          return filtered
        }, []),
        undo: client.edit_undo.reduce<ClientCommand[]>((filtered, {cmd: _cmd, elevated}) => {
          const cmd = _cmd.trim()
          if (cmd) {
            filtered.push({
              cmd,
              elevated
            })
          }
          return filtered
        }, [])
      }
      fetch("./api/clients/update", {
        credentials: 'include',
        headers: {
          'Content-Type': 'application/json'
        },
        method: 'POST',
        body: JSON.stringify(editedClient)
      })
      .then(resp => resp.json())
      .then(resp => {
        if (resp.status) {
          this.refreshClients();
        } else {
          throw new Error(resp.message || resp.error);
        }
      })
      .catch(err => {
        alert(this.$t('pin.save_client_error') + err);
      })
      .finally(() => {
        setTimeout(() => {
          this.refreshClients();
        }, 1000);
      });
    },
    checkPermission(perm: number, permission: Permission) {
      return (perm & permissionMapping[permission]) !== 0;
    },
    isSuppressed(perm: number, _permission: Permission, suppressed_by: Permission[]) {
      for (const suppressed of suppressed_by) {
        if (this.checkPermission(perm, suppressed)) {
          return true;
        }
      }
      return false;
    },
    togglePermission(client: Client, permission: Permission) {
      client.editPerm ^= permissionMapping[permission];
    },
    validateModeOverride(event: Event) {
      const input = event.target;
      if (!(input instanceof HTMLInputElement)) return;
      if (!isValidModeOverride(input.value)) {
        input.setCustomValidity(this.$t('pin.display_mode_override_error'));
      } else {
        input.setCustomValidity('');
      }

      input.reportValidity();
    },
    disconnectClient(uuid: string) {
      fetch("./api/clients/disconnect", {
        credentials: 'include',
        headers: {
          'Content-Type': 'application/json'
        },
        method: 'POST',
        body: JSON.stringify({ uuid })
      }).finally(() => {
        setTimeout(() => {
          this.refreshClients();
        }, 1000);
      });
    },
    unpairAll() {
      this.unpairAllPressed = true;
      fetch("./api/clients/unpair-all", {
        credentials: 'include',
        method: 'POST',
        headers: {
          'Content-Type': 'application/json'
        },
      })
        .then((r) => r.json())
        .then((r) => {
          this.unpairAllPressed = false;
          this.unpairAllStatus = r.status;
          setTimeout(() => {
            this.unpairAllStatus = null;
          }, 5000);
          this.refreshClients();
        });
    },
    unpairSingle(uuid: string) {
      fetch("./api/clients/unpair", {
        credentials: 'include',
        headers: {
          'Content-Type': 'application/json'
        },
        method: 'POST',
        body: JSON.stringify({ uuid })
      })
        .then((r) => r.json())
        .then((r) => {
          if (r.status === true) {
            this.showApplyMessage = true;
          } else {
            alert(this.$t('pin.unpair_single_error') + (r.error || ''));
          }
        })
        .catch((e) => {
          alert(this.$t('pin.unpair_single_error') + e);
        })
        .finally(() => {
          this.refreshClients();
        });
    },
    formatUptime(seconds: number) {
      const total = Math.max(0, Math.floor(seconds || 0));
      const hours = Math.floor(total / 3600);
      const minutes = Math.floor((total % 3600) / 60);
      if (hours > 0) return `${hours}h ${minutes}m`;
      if (minutes > 0) return `${minutes}m`;
      return `${total}s`;
    },
    refreshSessions() {
      fetch("./api/sessions/list", { credentials: 'include' })
        .then((response) => response.json())
        .then((response) => {
          this.sessionsSupported = !!response.supported;
          this.sessions = response.sessions || [];
        })
        .catch((e) => {
          console.error(e);
        });
    },
    endSession(session: RunningSession) {
      const name = session.client_name || this.$t('pin.unpair_single_unknown');
      // Confirmed because this is not recoverable from the client's side: it
      // ends somebody's desktop, and anything unsaved in it goes with it.
      if (!confirm(this.$t('pin.sessions_end_confirm', { name }))) {
        return;
      }
      this.endingSession = session.uuid;
      fetch("./api/sessions/terminate", {
        credentials: 'include',
        headers: {
          'Content-Type': 'application/json'
        },
        method: 'POST',
        body: JSON.stringify({ uuid: session.uuid })
      })
        .then((r) => r.json())
        .then((r) => {
          if (!r.status) {
            alert(this.$t('pin.sessions_end_error') + (r.error || ''));
          }
        })
        .catch((e) => {
          alert(this.$t('pin.sessions_end_error') + e);
        })
        .finally(() => {
          this.endingSession = null;
          setTimeout(() => {
            this.refreshSessions();
            this.refreshClients();
          }, 1000);
        });
    },
    refreshClients() {
      if (currentEditingClient) {
        this.cancelEdit(currentEditingClient);
      }
      fetch("./api/clients/list", { credentials: 'include' })
        .then((response) => response.json())
        .then((response: { status: boolean; named_certs?: SavedClient[]; platform: string }) => {
          if (response.status && response.named_certs && response.named_certs.length) {
            this.platform = response.platform
            this.clients = response.named_certs.map(({
              name,
              uuid,
              display_mode,
              perm,
              connected,
              do: _do,
              undo,
              allow_client_commands,
              always_use_virtual_display,
              allow_direct_internet = false,
              enable_legacy_ordering
            }) => {
              const permInt = Number.parseInt(String(perm), 10);
              return {
                name,
                uuid,
                display_mode,
                perm: permInt,
                connected,
                editing: false,
                editPerm: permInt,
                editName: name,
                editDisplayMode: display_mode,
                editAllowClientCommands: allow_client_commands,
                editAlwaysUseVirtualDisplay: always_use_virtual_display,
                editAllowDirectInternet: allow_direct_internet,
                editEnableLegacyOrdering: enable_legacy_ordering,
                edit_do: [],
                edit_undo: [],
                do: _do,
                undo,
                allow_client_commands,
                enable_legacy_ordering,
                always_use_virtual_display,
                allow_direct_internet
              }
            })
            currentEditingClient = null;
          } else {
            this.clients = [];
          }
        })
        .catch(e => {
          console.error(e)
          location.reload();
        });
    },
  }
});
</script>

<template>
  <Navbar></Navbar>
  <main id="content" class="container workspace-page">
    <header class="workspace-heading">
      <h1>{{ $t('pin.device_management') }}</h1>
    </header>
    <section class="portal-panel pairing-panel" aria-labelledby="pair-heading">
      <p class="visually-hidden" role="status">{{ currentTab !== '#OTP' ? pairHeading : '' }}</p>
      <form v-if="currentTab !== '#OTP'" id="form" class="pairing-form" @submit.prevent="registerDevice">
        <template v-if="pendingPairs.length === 0">
          <h2 id="pair-heading" class="portal-heading">{{ pairHeading }}</h2>
          <p class="mb-0">{{ $t('pin.pair_how') }}</p>
          <p class="pairing-waiting mb-0"><span class="spinner-border spinner-border-sm" aria-hidden="true"></span> {{ $t('pin.pair_waiting') }}</p>
        </template>
        <template v-else>
          <h2 id="pair-heading" class="portal-heading">{{ pairHeading }}</h2>
          <p v-if="pendingPairs.length === 1 && pendingPairId" class="mb-0 text-body-secondary">{{ $t('pin.pair_address', { address: pendingPairs[0].address }) }}</p>
          <fieldset v-else :aria-label="$t('pin.pending_choose')">
            <div v-for="request in pendingPairs" :key="request.id" class="form-check">
              <input class="form-check-input" type="radio" name="pending-pair" :id="`pending-${request.id}`" :value="request.id" v-model="pendingPairId" @change="pendingPairPicked = false" />
              <label class="form-check-label" :for="`pending-${request.id}`">{{ request.name || $t('pin.unpair_single_unknown') }} <span class="text-body-secondary">{{ request.address }}</span></label>
            </div>
            <div v-if="!pendingPairAutoPick && !pendingPairId" class="form-text text-warning-emphasis" role="status">{{ $t('pin.pending_replaced') }}</div>
          </fieldset>
          <div class="pairing-row">
            <div class="pairing-pin">
              <label for="pin-input" class="form-label">{{ $t('pin.pin_label') }}</label>
              <input type="text" pattern="\d{4}" inputmode="numeric" autocomplete="one-time-code" maxlength="4"
                     id="pin-input" v-model="pin" class="form-control" required />
            </div>
            <div class="pairing-name">
              <label for="name-input" class="form-label">{{ $t('pin.device_name') }}</label>
              <input type="text" id="name-input" v-model="pinName" class="form-control" />
            </div>
            <button class="btn btn-primary" :disabled="!pendingPairId || pairSending">{{ $t('pin.pair_button') }}</button>
          </div>
          <p class="form-text mb-0">{{ $t('pin.warning_msg') }}</p>
        </template>
        <div v-if="pairStatus === 'pending'" class="alert alert-info" role="status">{{ $t('pin.pair_pending') }}</div>
        <div v-else-if="pairStatus === 'failure'" class="alert alert-danger" role="alert">{{ $t('pin.pair_failure') }}</div>
      </form>
      <form v-else class="pairing-form" @submit.prevent="requestOTP">
        <h2 id="pair-heading" class="portal-heading">{{ $t('pin.otp_pairing') }}</h2>
        <p class="mb-0">{{ $t('pin.otp_msg') }}</p>
        <div v-show="editingHost || (otp && hostAddr)" id="qrRef"></div>
        <div v-if="editingHost || (otp && hostAddr)" class="pairing-address">
          <a :href="deepLink">art://{{ hostAddr }}:{{ hostPort }}</a>
          <button type="button" class="btn btn-sm btn-outline-primary" :aria-label="$t('pin.edit_host')" @click="editHost">
            <i class="fa-solid fa-pen-to-square" aria-hidden="true"></i>
          </button>
        </div>
        <output v-if="otp" class="pairing-code" :aria-label="$t('navbar.pin')" aria-live="polite">{{ otp }}</output>
        <div v-if="editingHost" class="pairing-row">
          <div class="pairing-name">
            <label for="host-address" class="form-label">{{ $t('pin.host_address') }}</label>
            <input type="text" id="host-address" v-model="hostAddr" autofocus class="form-control" />
          </div>
          <div class="pairing-pin">
            <label for="host-port" class="form-label">{{ $t('config.port') }}</label>
            <input type="text" id="host-port" v-model="hostPort" class="form-control" />
          </div>
          <button type="button" class="btn btn-primary" :disabled="!canSaveHost" @click="saveHost">{{ $t('_common.save') }}</button>
        </div>
        <template v-else>
          <div class="pairing-row">
            <div class="pairing-name">
              <label for="otp-passphrase" class="form-label">{{ $t('pin.otp_passphrase') }}</label>
              <input type="text" id="otp-passphrase" pattern="[0-9a-zA-Z]{4,}" v-model="passphrase" required class="form-control" />
            </div>
            <div class="pairing-name">
              <label for="otp-device-name" class="form-label">{{ $t('pin.device_name') }}</label>
              <input type="text" id="otp-device-name" v-model="deviceName" class="form-control" />
            </div>
            <button class="btn btn-primary">{{ $t('pin.generate_pin') }}</button>
          </div>
          <p class="form-text mb-0">{{ $t('pin.otp_passphrase_desc') }}</p>
        </template>
        <div v-if="otpMessage" class="alert" :class="['alert-' + otpStatus]">{{ otpMessage }}</div>
      </form>
      <a v-if="currentTab !== '#OTP'" class="pairing-switch" href="#OTP" @click.prevent="switchTab('#OTP')">{{ $t('pin.use_otp') }}</a>
      <a v-else class="pairing-switch" href="#PIN" @click.prevent="switchTab('#PIN')">{{ $t('pin.use_pin') }}</a>
    </section>
    <!-- Manage Clients -->
    <section class="card pairing-section" aria-labelledby="unpair">
      <div class="card-body">
        <div class="p-2">
          <div class="workspace-toolbar pairing-section-header">
            <h2 id="unpair" class="portal-heading">{{ $t('pin.paired_devices') }}</h2>
            <button v-if="clients.length > 0" class="btn btn-outline-danger" :disabled="unpairAllPressed" @click="unpairAll">
              {{ $t('pin.unpair_all') }}
            </button>
          </div>
          <p class="mt-2 mb-0 text-body-secondary">{{ $t('pin.device_management_warning') }} <a :href="hermesDocs.clientPermissions" target="_blank" rel="noopener noreferrer">{{ $t('_common.learn_more') }}</a></p>
          <div id="apply-alert" class="alert alert-success d-flex align-items-center mt-3" :style="{ 'display': (showApplyMessage ? 'flex !important': 'none !important') }">
            <div class="me-2"><b>{{ $t('_common.success') }}</b> {{ $t('pin.unpair_single_success') }}</div>
            <button class="btn btn-success ms-auto apply" @click="clickedApplyBanner">{{ $t('_common.dismiss') }}</button>
          </div>
          <div class="alert alert-success mt-3" v-if="unpairAllStatus === true">
            {{ $t('pin.unpair_all_success') }}
          </div>
          <div class="alert alert-danger mt-3" v-if="unpairAllStatus === false">
            {{ $t('pin.unpair_all_error') }}
          </div>
        </div>
      </div>
      <ul id="client-list" class="list-group list-group-flush" v-if="clients && clients.length > 0">
        <template v-for="client in clients" :key="client.uuid">
          <form v-if="client.editing" class="list-group-item device-editor" @submit.prevent="saveClient(client)">
            <div class="mb-3 device-editor-name">
              <label :for="`name-${client.uuid}`" class="form-label">{{ $t('pin.name') }}</label>
              <input :id="`name-${client.uuid}`" v-model="client.editName" class="form-control" type="text">
            </div>
            <div class="device-permissions mb-3">
              <fieldset v-for="group in permissionGroups" :key="group.name">
                <legend>{{ $t(group.label) }}</legend>
                <div v-for="perm in group.permissions" :key="perm.name" class="form-check">
                  <input type="checkbox" class="form-check-input" :id="`${perm.name}-${client.uuid}`"
                         :disabled="isSuppressed(client.editPerm, perm.name, perm.suppressed_by)"
                         :checked="isSuppressed(client.editPerm, perm.name, perm.suppressed_by) || checkPermission(client.editPerm, perm.name)"
                         @change="togglePermission(client, perm.name)">
                  <label class="form-check-label" :for="`${perm.name}-${client.uuid}`">{{ $t(`permissions.${perm.name}`) }}</label>
                </div>
              </fieldset>
            </div>
            <div class="form-check mb-3">
              <input type="checkbox" class="form-check-input" :id="`internet-${client.uuid}`" v-model="client.editAllowDirectInternet"
                     :aria-describedby="`direct-internet-help-${client.uuid}`">
              <label class="form-check-label" :for="`internet-${client.uuid}`">{{ $t('permissions.allow_direct_internet') }}</label>
              <div :id="`direct-internet-help-${client.uuid}`" class="form-text">{{ $t('pin.allow_direct_internet_desc') }}</div>
            </div>

            <!-- Enable legacy ordering -->
            <Checkbox class="mb-3"
                      id="enable_legacy_ordering"
                      label="pin.enable_legacy_ordering"
                      desc="pin.enable_legacy_ordering_desc"
                      v-model="client.editEnableLegacyOrdering"
                      default="true"
            ></Checkbox>

            <!-- Display Mode Override -->
            <div class="mb-3 mt-2">
              <label for="display_mode_override" class="form-label">{{ $t('pin.display_mode_override') }}</label>
              <input
                type="text"
                class="form-control"
                id="display_mode_override"
                v-model="client.editDisplayMode"
                placeholder="1920x1080x59.94"
                @input="validateModeOverride"
              />
              <div class="form-text">{{ $t('pin.display_mode_override_desc') }} <a :href="hermesDocs.displayMode" target="_blank" rel="noopener noreferrer">{{ $t('_common.learn_more') }}</a></div>
            </div>

            <!-- Allow client commands -->
            <Checkbox class="mb-3"
                      id="allow_client_commands"
                      label="pin.allow_client_commands"
                      desc="pin.allow_client_commands_desc"
                      v-model="client.editAllowClientCommands"
                      default="true"
            ></Checkbox>

            <!-- connect/disconnect commands -->
            <div class="mb-3 mt-2 d-flex flex-column" v-for="cmdType in clientCommandGroups" :key="cmdType" v-if="client.editAllowClientCommands">
              <label class="mb-0 form-label">{{ $t(`pin.client_${cmdType}_cmd`) }}</label>
              <div class="form-text">{{ $t(`pin.client_${cmdType}_cmd_desc`) }} <a :href="hermesDocs.preparationCommands" target="_blank" rel="noopener noreferrer">{{ $t('_common.learn_more') }}</a></div>
              <table class="mt-2 table" v-if="client[`edit_${cmdType}`].length > 0">
                <thead>
                  <tr>
                    <th style="width: 80%"><i class="fas fa-terminal"></i> {{ $t('_common.cmd_val') }}</th>
                    <th style="min-width: 110px;"></th>
                  </tr>
                </thead>
                <tbody>
                <tr v-for="(c, i) in client[`edit_${cmdType}`]">
                  <td>
                    <input type="text" class="form-control monospace" v-model="c.cmd" />
                  </td>
                  <td>
                    <button type="button" class="btn btn-danger me-2" @click="removeCmd(client[`edit_${cmdType}`], i)">
                      <i class="fas fa-trash"></i>
                    </button>
                    <button type="button" class="btn btn-success" @click="addCmd(client[`edit_${cmdType}`], i)">
                      <i class="fas fa-plus"></i>
                    </button>
                  </td>
                </tr>
                </tbody>
              </table>
              <button type="button" class="mt-2 btn btn-sm btn-outline-primary align-self-start" @click="addCmd(client[`edit_${cmdType}`], -1)">
                &plus; {{ $t('config.add') }}
              </button>
            </div>
            <div class="device-editor-actions">
              <button type="submit" class="btn btn-primary">{{ $t('_common.save') }}</button>
              <button type="button" class="btn btn-outline-primary" @click="cancelEdit(client)">{{ $t('_common.cancel') }}</button>
            </div>
          </form>
          <div v-else class="list-group-item paired-device">
            <div class="flex-grow-1">
              <b :id="`client-${client.uuid}`">{{ client.name || $t('pin.unpair_single_unknown') }}</b>
              <span v-if="client.connected" class="badge bg-success ms-2">{{ $t('pin.connected') }}</span>
              <div class="small text-body-secondary">{{ $t(checkPermission(client.perm, 'launch') ? 'pin.can_launch' : 'pin.cannot_launch') }}<span v-if="client.allow_direct_internet" class="ms-1">{{ $t('pin.can_internet') }}</span></div>
            </div>
            <button v-if="client.connected" type="button" class="btn btn-sm btn-outline-primary" :aria-describedby="`client-${client.uuid}`" @click="disconnectClient(client.uuid)">{{ $t('pin.disconnect') }}</button>
            <button type="button" class="btn btn-sm btn-outline-primary" :aria-describedby="`client-${client.uuid}`" @click="editClient(client)">{{ $t('pin.edit') }}</button>
            <button type="button" class="btn btn-sm btn-outline-danger" :aria-describedby="`client-${client.uuid}`" @click="unpairSingle(client.uuid)">{{ $t('pin.unpair') }}</button>
          </div>
        </template>
      </ul>
      <ul v-else class="list-group list-group-flush">
        <div class="list-group-item p-3 text-center"><em>{{ $t('pin.unpair_single_no_devices') }}</em></div>
      </ul>
    </section>
    <!-- Isolated sessions -->
    <section class="card pairing-section" aria-labelledby="sessions" v-if="sessionsSupported">
      <div class="card-body">
        <div class="p-2">
          <div class="workspace-toolbar pairing-section-header">
            <h2 id="sessions" class="portal-heading"><i class="fa-solid fa-layer-group hermes-icon-teal" aria-hidden="true"></i> {{ $t('pin.sessions') }}</h2>
            <button class="btn btn-outline-primary" :aria-label="$t('pin.refresh_sessions')" @click="refreshSessions">
              <i class="fa-solid fa-arrows-rotate" aria-hidden="true"></i>
            </button>
          </div>
          <p class="mt-3 mb-0">{{ $t('pin.sessions_desc') }}</p>
        </div>
      </div>
      <ul class="list-group list-group-flush" v-if="sessions.length > 0">
        <div v-for="session in sessions" :key="session.id" class="list-group-item d-flex align-items-center flex-wrap">
          <div class="p-2 flex-grow-1">
            <div class="d-flex align-items-center flex-wrap">
              <span class="badge me-2" :class="session.running ? 'bg-success' : 'bg-secondary'">
                {{ session.running ? $t('pin.sessions_running') : $t('pin.sessions_stopped') }}
              </span>
              <span class="badge me-2" :class="session.streaming ? 'bg-primary' : 'bg-warning text-dark'">
                {{ session.streaming ? $t('pin.sessions_attached') : $t('pin.sessions_detached') }}
              </span>
              <b class="me-2">{{ session.client_name || $t('pin.unpair_single_unknown') }}</b>
              <span class="text-body-secondary">{{ session.app_name }}</span>
            </div>
            <small class="text-body-secondary">
              {{ session.account_user
                   ? $t('pin.sessions_as_user', { user: session.account_user, uid: session.account_uid })
                   : $t('pin.sessions_as_host') }}
              &middot; {{ session.profile }}<template v-if="session.compositor"> / {{ session.compositor }}</template>
              <template v-if="session.seat"> &middot; {{ session.seat }}</template>
              &middot; {{ formatUptime(session.uptime_seconds) }}
            </small>
          </div>
          <button class="me-2 btn btn-danger" :disabled="endingSession === session.uuid" @click="endSession(session)">
            <i class="fas fa-power-off"></i>
          </button>
        </div>
      </ul>
      <ul v-else class="list-group list-group-flush">
        <div class="list-group-item p-3 text-center"><em>{{ $t('pin.sessions_none') }}</em></div>
      </ul>
    </section>
  </main>
</template>

<style scoped>
.pairing-panel {
  margin-bottom: 1rem;
}

.pairing-form {
  display: grid;
  gap: .85rem;
}

.pairing-form .alert,
.pairing-form .portal-heading {
  margin-bottom: 0;
}

.pairing-form .portal-heading {
  min-width: 0;
  overflow-wrap: anywhere;
}

.pairing-row {
  display: flex;
  flex-wrap: wrap;
  align-items: end;
  gap: .85rem;
}

.pairing-pin {
  flex: 0 1 9rem;
}

.pairing-name {
  flex: 1 1 14rem;
  max-width: 24rem;
}

#pin-input {
  padding-block: 0;
  height: calc(1.5em + .75rem + 2px);
  font-family: var(--bs-font-monospace);
  font-weight: 650;
  letter-spacing: .3em;
}

#qrRef {
  justify-self: start;
}

.pairing-waiting {
  display: flex;
  align-items: center;
  gap: .6rem;
  color: var(--bs-secondary-color);
}

.pairing-switch {
  display: inline-block;
  margin-top: 1rem;
}

.device-editor {
  padding: 1.1rem 1.5rem;
}

.device-editor-name {
  max-width: 24rem;
}

.device-permissions {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(13rem, 1fr));
  gap: 1rem 1.5rem;
}

.device-permissions legend {
  margin-bottom: .35rem;
  font-size: 1rem;
  font-weight: 700;
}

.device-editor-actions {
  display: flex;
  gap: .5rem;
  padding-top: .35rem;
}

.paired-device {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: .5rem;
  padding: .85rem 1.5rem;
}

.pairing-address {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: .75rem;
  overflow-wrap: anywhere;
}

.pairing-code {
  padding: .65rem 1rem;
  border-radius: var(--hermes-control-radius);
  background: var(--hermes-tile);
  color: var(--hermes-accent-text);
  font: 650 clamp(1.45rem, 6vw, 2.15rem) var(--bs-font-monospace);
  letter-spacing: .12em;
  text-align: center;
}

.pairing-section-header {
  justify-content: space-between;
}

.pairing-section-header h2 {
  margin: 0;
}

.pairing-section .list-group-item {
  background: var(--hermes-panel);
}

.pairing-section .list-group-item .flex-grow-1 {
  min-width: 0;
  overflow-wrap: anywhere;
}

@media (max-width: 575px) {
  .paired-device > .flex-grow-1 {
    flex-basis: 100%;
  }
}
</style>
