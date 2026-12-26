import ancoNapi from 'libanco_napi.so';

export interface AncoAppInfo {
  package: string;
  label: string;
  versionName: string;
  isSystem: boolean;
  hasLauncher: boolean;
  apkSize: number;
  dataSize: number;
  cacheSize: number;
  apkPath: string;
  dataDir: string;
  iconPath: string;
  permissions: string[];
}

export interface AncoStatus {
  ok: boolean;
  state: string;
  androidVersion: string;
  buildNumber: string;
  securityPatch: string;
}

export interface AncoEvent {
  event: string;
  package: string;
  label?: string;
  isSystem?: boolean;
  iconPath?: string;
}

interface RpcBaseResp {
  ok: boolean;
  error?: string;
}

interface ListAppsResp extends RpcBaseResp {
  apps?: AncoAppInfo[];
}

interface EventsResp extends RpcBaseResp {
  events?: AncoEvent[];
}

interface IconResp extends RpcBaseResp {
  base64?: string;
}

interface BackupResp extends RpcBaseResp {
  backupPath?: string;
}

export class AncoBridge {
  static async rpcRaw(payload: object): Promise<string> {
    return await ancoNapi.rpc(JSON.stringify(payload));
  }

  static setStreamActive(active: boolean): void {
    ancoNapi.setStreamActive(active);
  }

  static setSurfaceId(surfaceId: string): void {
    ancoNapi.setSurfaceId(surfaceId);
  }

  static sendTouch(action: number, x: number, y: number): void {
    ancoNapi.rpc(JSON.stringify({ cmd: 'touch', action: action, x: x, y: y }));
  }

  static async getStatus(): Promise<AncoStatus> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'status' });
      return JSON.parse(raw) as AncoStatus;
    } catch (_e) {
      return {
        ok: false,
        state: 'stopped',
        androidVersion: '15',
        buildNumber: 'V1TCS35M.88-16-1',
        securityPatch: '2025-10-01'
      };
    }
  }

  static async startContainer(startup: string): Promise<boolean> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'start_container', startup: startup });
      const res = JSON.parse(raw) as RpcBaseResp;
      return res.ok;
    } catch (_e) {
      return false;
    }
  }

  static async stopContainer(): Promise<boolean> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'stop_container' });
      const res = JSON.parse(raw) as RpcBaseResp;
      return res.ok;
    } catch (_e) {
      return false;
    }
  }

  static async listApps(includeSystem: boolean): Promise<AncoAppInfo[]> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'list_apps', include_system: includeSystem });
      const res = JSON.parse(raw) as ListAppsResp;
      if (res.ok && res.apps) {
        return res.apps;
      }
    } catch (_e) {}
    return [];
  }

  static async launchApp(pkg: string): Promise<boolean> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'launch', package: pkg });
      const res = JSON.parse(raw) as RpcBaseResp;
      return res.ok;
    } catch (_e) {
      return false;
    }
  }

  static async sendBack(): Promise<void> {
    try {
      await AncoBridge.rpcRaw({ cmd: 'back' });
    } catch (_e) {}
  }

  static async clearCache(pkg: string): Promise<boolean> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'clear_cache', package: pkg });
      return (JSON.parse(raw) as RpcBaseResp).ok;
    } catch (_e) {
      return false;
    }
  }

  static async clearData(pkg: string): Promise<boolean> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'clear_data', package: pkg });
      return (JSON.parse(raw) as RpcBaseResp).ok;
    } catch (_e) {
      return false;
    }
  }

  static async uninstallApp(pkg: string): Promise<boolean> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'uninstall', package: pkg });
      return (JSON.parse(raw) as RpcBaseResp).ok;
    } catch (_e) {
      return false;
    }
  }

  static async backupApp(app: AncoAppInfo, includeData: boolean): Promise<string> {
    try {
      const raw = await AncoBridge.rpcRaw({
        cmd: 'backup_app',
        package: app.package,
        apkPath: app.apkPath,
        dataDir: app.dataDir,
        includeData: includeData ? 'true' : 'false'
      });
      const res = JSON.parse(raw) as BackupResp;
      return res.ok && res.backupPath ? res.backupPath : '';
    } catch (_e) {
      return '';
    }
  }

  static async pollEvents(): Promise<AncoEvent[]> {
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'poll_events' });
      const res = JSON.parse(raw) as EventsResp;
      if (res.ok && res.events) {
        return res.events;
      }
    } catch (_e) {}
    return [];
  }

  static async getIconDataUri(iconPath: string): Promise<string> {
    if (!iconPath) return '';
    try {
      const raw = await AncoBridge.rpcRaw({ cmd: 'get_icon', path: iconPath });
      const res = JSON.parse(raw) as IconResp;
      if (res.ok && res.base64) {
        return 'data:image/png;base64,' + res.base64;
      }
    } catch (_e) {}
    return '';
  }

  static formatBytes(bytes: number): string {
    if (bytes <= 0) return '0 B';
    if (bytes < 1024) return `${bytes} B`;
    if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
    if (bytes < 1024 * 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(1)} MB`;
    return `${(bytes / (1024 * 1024 * 1024)).toFixed(2)} GB`;
  }
}
