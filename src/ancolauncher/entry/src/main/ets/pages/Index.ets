import promptAction from '@ohos.promptAction';
import common from '@ohos.app.ability.common';
import Want from '@ohos.app.ability.Want';
import { AncoAppInfo, AncoBridge, AncoEvent, AncoStatus } from '../entryability/AncoBridge';

@Entry
@Component
struct Index {
  @StorageLink('isForeground') isForeground: boolean = true;
  @StorageLink('pendingLaunchPkg') @Watch('onPendingLaunch') pendingLaunchPkg: string = '';

  @State currentTab: number = 0;
  @State showAndroidView: boolean = false;
  @State activeAndroidPkg: string = '';

  @State status: AncoStatus = {
    ok: false,
    state: 'stopped',
    androidVersion: '15',
    buildNumber: 'V1TCS35M.88-16-1',
    securityPatch: '2025-10-01'
  };

  @State launcherApps: AncoAppInfo[] = [];
  @State managerApps: AncoAppInfo[] = [];
  @State iconCache: Record<string, string> = {};
  @State showSystemApps: boolean = false;
  @State searchQuery: string = '';
  @State expandedPkg: string = '';

  // Settings & Developer Mode
  @State devMode: boolean = false;
  @State buildTapCount: number = 0;
  @State multiTaskMode: boolean = false;
  @State pinPreference: string = 'ask'; // 'ask' | 'always' | 'never'
  @State desktopPinnedPkgs: string[] = [];

  private pollTimer: number = -1;
  private xcCtrl: XComponentController = new XComponentController();
  private xcW: number = 360;
  private xcH: number = 800;

  aboutToAppear(): void {
    this.refreshAll();
    this.pollTimer = setInterval(() => {
      this.tickPoll();
    }, 2500);
  }

  aboutToDisappear(): void {
    if (this.pollTimer >= 0) {
      clearInterval(this.pollTimer);
      this.pollTimer = -1;
    }
    AncoBridge.setStreamActive(false);
  }

  onPageShow(): void {
    if (this.showAndroidView) {
      AncoBridge.setStreamActive(true);
    }
  }

  onPageHide(): void {
    AncoBridge.setStreamActive(false);
  }

  onBackPress(): boolean {
    if (this.showAndroidView && this.isForeground) {
      AncoBridge.sendBack();
      return true;
    }
    return false;
  }

  onPendingLaunch(): void {
    if (this.pendingLaunchPkg) {
      const pkg = this.pendingLaunchPkg;
      this.pendingLaunchPkg = '';
      this.openAndroidApp(pkg);
    }
  }

  async tickPoll(): Promise<void> {
    const st = await AncoBridge.getStatus();
    const prev = this.status.state;
    this.status = st;
    if (st.state === 'running' && prev !== 'running') {
      await this.refreshApps();
    }
    if (st.state === 'running') {
      const evs: AncoEvent[] = await AncoBridge.pollEvents();
      for (const ev of evs) {
        if (ev.event === 'package_added' && !ev.isSystem) {
          await this.refreshApps();
          this.handleNewAppInstalled(ev);
        } else if (ev.event === 'package_removed') {
          await this.refreshApps();
        }
      }
    }
  }

  async refreshAll(): Promise<void> {
    this.status = await AncoBridge.getStatus();
    if (this.status.state === 'running') {
      await this.refreshApps();
    }
  }

  async refreshApps(): Promise<void> {
    const all = await AncoBridge.listApps(true);
    this.managerApps = all;
    this.launcherApps = all.filter((a: AncoAppInfo) =>
      a.hasLauncher && (!a.isSystem || a.package === 'com.android.vending')
    );
    // Lazy-load icons for launcher apps
    for (const app of this.launcherApps) {
      if (app.iconPath && !this.iconCache[app.package]) {
        const uri = await AncoBridge.getIconDataUri(app.iconPath);
        if (uri) {
          this.iconCache[app.package] = uri;
        }
      }
    }
  }

  handleNewAppInstalled(ev: AncoEvent): void {
    const appName = ev.label ? ev.label : ev.package;
    if (this.pinPreference === 'never') {
      promptAction.showToast({ message: `${appName} added to ancolauncher` });
      return;
    }
    if (this.pinPreference === 'always') {
      this.pinToHarmonyHome(ev.package, appName);
      return;
    }
    AlertDialog.show({
      title: 'New Android App Installed',
      message: `Add "${appName}" shortcut to the HarmonyOS NEXT home screen as well?`,
      primaryButton: {
        value: 'No, keep in ancolauncher',
        action: () => {}
      },
      secondaryButton: {
        value: 'Add to Home Screen',
        action: () => {
          this.pinToHarmonyHome(ev.package, appName);
        }
      }
    });
  }

  pinToHarmonyHome(pkg: string, appName: string): void {
    if (!this.desktopPinnedPkgs.includes(pkg)) {
      this.desktopPinnedPkgs = [...this.desktopPinnedPkgs, pkg];
    }
    promptAction.showToast({ message: `Pinned "${appName}" shortcut (${pkg})` });
  }

  async openAndroidApp(pkg: string): Promise<void> {
    if (this.status.state !== 'running') {
      await AncoBridge.startContainer(pkg);
      this.status = await AncoBridge.getStatus();
      promptAction.showToast({ message: 'Booting Android 15 container...' });
    } else {
      await AncoBridge.launchApp(pkg);
    }

    if (this.multiTaskMode && pkg !== '__HOME__') {
      const ctx = AppStorage.get<common.UIAbilityContext>('ancoAbilityContext');
      if (ctx) {
        const want: Want = {
          bundleName: 'com.ari.ancolauncher',
          abilityName: 'AndroidAppAbility',
          parameters: {
            targetPackage: pkg
          }
        };
        ctx.startAbility(want);
        return;
      }
    }

    this.activeAndroidPkg = pkg;
    this.showAndroidView = true;
    AncoBridge.setStreamActive(true);
  }

  closeAndroidView(): void {
    this.showAndroidView = false;
    AncoBridge.setStreamActive(false);
  }

  onBuildNumberTap(): void {
    if (this.devMode) {
      promptAction.showToast({ message: 'Developer Mode is already enabled.' });
      return;
    }
    this.buildTapCount += 1;
    const rem = 7 - this.buildTapCount;
    if (rem > 0 && rem <= 4) {
      promptAction.showToast({ message: `${rem} more taps to enable Developer Mode` });
    } else if (rem <= 0) {
      this.buildTapCount = 0;
      AlertDialog.show({
        title: 'Enable Developer Mode?',
        message: 'WARNING: Developer Mode disables system-app uninstall safeguards and allows booting directly into the raw Android Home Screen. Misuse can permanently damage the anco container.',
        primaryButton: {
          value: 'Cancel',
          action: () => {}
        },
        secondaryButton: {
          value: 'OK',
          fontColor: '#D93025',
          action: () => {
            this.devMode = true;
            promptAction.showToast({ message: 'Developer Mode unlocked' });
          }
        }
      });
    }
  }

  confirmUninstall(app: AncoAppInfo): void {
    if (app.isSystem && !this.devMode) {
      AlertDialog.show({
        title: 'System App Protected',
        message: `"${app.label}" is a system app. Uninstalling it is blocked to protect the container. Unlock Developer Mode in the About tab to override safeguards.`,
        confirm: {
          value: 'OK',
          action: () => {}
        }
      });
      return;
    }
    AlertDialog.show({
      title: `Uninstall ${app.label}?`,
      message: `Package: ${app.package}`,
      primaryButton: { value: 'Cancel', action: () => {} },
      secondaryButton: {
        value: 'Uninstall',
        fontColor: '#D93025',
        action: async () => {
          const ok = await AncoBridge.uninstallApp(app.package);
          promptAction.showToast({ message: ok ? `Uninstalled ${app.label}` : 'Uninstall failed' });
          await this.refreshApps();
        }
      }
    });
  }

  showBackupDialog(app: AncoAppInfo): void {
    AlertDialog.show({
      title: `Backup ${app.label}`,
      message: 'Choose what to include in the backup:',
      primaryButton: {
        value: 'APK Only',
        action: async () => {
          const path = await AncoBridge.backupApp(app, false);
          promptAction.showToast({ message: path ? `Saved: ${path}` : 'Backup failed' });
        }
      },
      secondaryButton: {
        value: 'APK + App Data',
        action: async () => {
          const path = await AncoBridge.backupApp(app, true);
          promptAction.showToast({ message: path ? `Saved: ${path}` : 'Backup failed' });
        }
      }
    });
  }

  filteredManagerApps(): AncoAppInfo[] {
    const q = this.searchQuery.trim().toLowerCase();
    return this.managerApps.filter((a: AncoAppInfo) => {
      if (!this.showSystemApps && a.isSystem) return false;
      if (!q) return true;
      return a.label.toLowerCase().includes(q) || a.package.toLowerCase().includes(q);
    });
  }

  @Builder
  HomeTab() {
    Scroll() {
      Column({ space: 14 }) {
        // Container Status Header
        Row({ space: 12 }) {
          Column({ space: 4 }) {
            Text('anco Android 15 Container')
              .fontSize(17)
              .fontWeight(FontWeight.Bold)
              .fontColor($r('sys.color.ohos_id_color_text_primary'))
            Text(this.status.state === 'running'
              ? 'Warm & ready in background'
              : (this.status.state === 'booting' ? 'Booting container...' : 'Stopped'))
              .fontSize(13)
              .fontColor(this.status.state === 'running' ? '#1E8E3E' : $r('sys.color.ohos_id_color_text_secondary'))
          }
          .alignItems(HorizontalAlign.Start)
          .layoutWeight(1)

          Button(this.status.state === 'running' ? 'Stop' : 'Start')
            .type(ButtonType.Capsule)
            .height(34)
            .backgroundColor(this.status.state === 'running' ? '#E53935' : '#0A59F7')
            .onClick(async () => {
              if (this.status.state === 'running') {
                await AncoBridge.stopContainer();
              } else {
                await AncoBridge.startContainer('__NONE__');
              }
              this.status = await AncoBridge.getStatus();
            })
        }
        .width('100%')
        .padding(16)
        .borderRadius(16)
        .backgroundColor($r('sys.color.ohos_id_color_card_bg'))

        // Pinned Google Play Store card
        Row({ space: 14 }) {
          Column() {
            Text('▶')
              .fontSize(24)
              .fontColor('#FFFFFF')
          }
          .width(48)
          .height(48)
          .borderRadius(12)
          .backgroundColor('#0F9D58')
          .justifyContent(FlexAlign.Center)

          Column({ space: 3 }) {
            Text('Google Play Store')
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor($r('sys.color.ohos_id_color_text_primary'))
            Text('Download & update Android apps')
              .fontSize(12)
              .fontColor($r('sys.color.ohos_id_color_text_secondary'))
          }
          .alignItems(HorizontalAlign.Start)
          .layoutWeight(1)

          Button('Open')
            .type(ButtonType.Capsule)
            .height(32)
            .onClick(() => this.openAndroidApp('com.android.vending'))
        }
        .width('100%')
        .padding(14)
        .borderRadius(16)
        .backgroundColor($r('sys.color.ohos_id_color_card_bg'))

        if (this.devMode) {
          Button('Open Android Home Screen (Developer)')
            .width('100%')
            .height(40)
            .borderRadius(12)
            .backgroundColor('#5E35B1')
            .onClick(() => this.openAndroidApp('__HOME__'))
        }

        Row() {
          Text('Installed Apps')
            .fontSize(15)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('sys.color.ohos_id_color_text_primary'))
          Blank()
          Text(`${this.launcherApps.length} apps`)
            .fontSize(12)
            .fontColor($r('sys.color.ohos_id_color_text_secondary'))
        }
        .width('100%')
        .padding({ top: 4 })

        if (this.launcherApps.length === 0) {
          Column({ space: 8 }) {
            Text(this.status.state === 'running'
              ? 'No user apps installed yet. Open Google Play Store to install apps!'
              : 'Tap Start or open Google Play Store to boot the container.')
              .fontSize(13)
              .textAlign(TextAlign.Center)
              .fontColor($r('sys.color.ohos_id_color_text_secondary'))
          }
          .width('100%')
          .padding(28)
          .borderRadius(16)
          .backgroundColor($r('sys.color.ohos_id_color_card_bg'))
        } else {
          Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
            ForEach(this.launcherApps, (app: AncoAppInfo) => {
              Column({ space: 6 }) {
                if (this.iconCache[app.package]) {
                  Image(this.iconCache[app.package])
                    .width(52)
                    .height(52)
                    .borderRadius(12)
                } else {
                  Column() {
                    Text(app.label.substring(0, 1).toUpperCase())
                      .fontSize(22)
                      .fontWeight(FontWeight.Bold)
                      .fontColor('#FFFFFF')
                  }
                  .width(52)
                  .height(52)
                  .borderRadius(12)
                  .backgroundColor('#0A59F7')
                  .justifyContent(FlexAlign.Center)
                }
                Text(app.label)
                  .fontSize(12)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })
                  .fontColor($r('sys.color.ohos_id_color_text_primary'))
              }
              .width('25%')
              .padding(8)
              .onClick(() => this.openAndroidApp(app.package))
            }, (app: AncoAppInfo) => app.package)
          }
          .width('100%')
          .padding(8)
          .borderRadius(16)
          .backgroundColor($r('sys.color.ohos_id_color_card_bg'))
        }
      }
      .padding(16)
    }
    .width('100%')
    .height('100%')
    .align(Alignment.Top)
  }

  @Builder
  AppManagerTab() {
    Column({ space: 10 }) {
      Row({ space: 10 }) {
        TextInput({ placeholder: 'Search package or app name...', text: this.searchQuery })
          .layoutWeight(1)
          .height(38)
          .onChange((val: string) => {
            this.searchQuery = val;
          })
        Button('Refresh')
          .height(36)
          .onClick(() => this.refreshApps())
      }
      .width('100%')

      Row() {
        Text('Show System Apps')
          .fontSize(14)
          .fontColor($r('sys.color.ohos_id_color_text_primary'))
        Blank()
        Toggle({ type: ToggleType.Switch, isOn: this.showSystemApps })
          .onChange((isOn: boolean) => {
            this.showSystemApps = isOn;
          })
      }
      .width('100%')
      .padding({ left: 4, right: 4 })

      List({ space: 10 }) {
        ForEach(this.filteredManagerApps(), (app: AncoAppInfo) => {
          ListItem() {
            Column({ space: 8 }) {
              Row({ space: 10 }) {
                if (this.iconCache[app.package]) {
                  Image(this.iconCache[app.package])
                    .width(42)
                    .height(42)
                    .borderRadius(10)
                } else {
                  Column() {
                    Text(app.label.substring(0, 1).toUpperCase())
                      .fontSize(18)
                      .fontColor('#FFFFFF')
                  }
                  .width(42)
                  .height(42)
                  .borderRadius(10)
                  .backgroundColor(app.isSystem ? '#607D8B' : '#0A59F7')
                  .justifyContent(FlexAlign.Center)
                }

                Column({ space: 2 }) {
                  Row({ space: 6 }) {
                    Text(app.label)
                      .fontSize(15)
                      .fontWeight(FontWeight.Medium)
                      .fontColor($r('sys.color.ohos_id_color_text_primary'))
                    if (app.isSystem) {
                      Text('SYS')
                        .fontSize(10)
                        .fontColor('#FFFFFF')
                        .backgroundColor('#607D8B')
                        .padding({ left: 5, right: 5, top: 1, bottom: 1 })
                        .borderRadius(4)
                    }
                  }
                  Text(app.package)
                    .fontSize(11)
                    .fontColor($r('sys.color.ohos_id_color_text_secondary'))
                  Text(`APK ${AncoBridge.formatBytes(app.apkSize)} • Data ${AncoBridge.formatBytes(app.dataSize)} • Cache ${AncoBridge.formatBytes(app.cacheSize)}`)
                    .fontSize(11)
                    .fontColor($r('sys.color.ohos_id_color_text_secondary'))
                }
                .alignItems(HorizontalAlign.Start)
                .layoutWeight(1)
              }
              .width('100%')

              Row({ space: 6 }) {
                Button('Clear Cache').height(28).fontSize(11).onClick(async () => {
                  const ok = await AncoBridge.clearCache(app.package);
                  promptAction.showToast({ message: ok ? 'Cache cleared' : 'Failed' });
                  await this.refreshApps();
                })
                Button('Clear Data').height(28).fontSize(11).onClick(async () => {
                  const ok = await AncoBridge.clearData(app.package);
                  promptAction.showToast({ message: ok ? 'Data cleared' : 'Failed' });
                  await this.refreshApps();
                })
                Button('Backup').height(28).fontSize(11).onClick(() => this.showBackupDialog(app))
                Button('Uninstall')
                  .height(28)
                  .fontSize(11)
                  .backgroundColor(app.isSystem && !this.devMode ? '#9E9E9E' : '#D93025')
                  .onClick(() => this.confirmUninstall(app))
              }
              .width('100%')

              Text(this.expandedPkg === app.package
                ? `Hide Permissions (${app.permissions.length})`
                : `Show Permissions (${app.permissions.length})`)
                .fontSize(12)
                .fontColor('#0A59F7')
                .onClick(() => {
                  this.expandedPkg = this.expandedPkg === app.package ? '' : app.package;
                })

              if (this.expandedPkg === app.package) {
                Text(app.permissions.length > 0 ? app.permissions.join('\n') : 'No requested permissions')
                  .fontSize(11)
                  .fontColor($r('sys.color.ohos_id_color_text_secondary'))
                  .width('100%')
              }
            }
            .padding(12)
            .borderRadius(14)
            .backgroundColor($r('sys.color.ohos_id_color_card_bg'))
          }
        }, (app: AncoAppInfo) => app.package)
      }
      .layoutWeight(1)
      .width('100%')
    }
    .padding(16)
    .width('100%')
    .height('100%')
  }

  @Builder
  AboutTab() {
    Scroll() {
      Column({ space: 14 }) {
        // Container Info
        Column({ space: 10 }) {
          Text('anco Container Info')
            .fontSize(16)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('sys.color.ohos_id_color_text_primary'))

          Row() {
            Text('Android Version').fontSize(14).fontColor($r('sys.color.ohos_id_color_text_secondary'))
            Blank()
            Text(this.status.androidVersion).fontSize(14).fontColor($r('sys.color.ohos_id_color_text_primary'))
          }.width('100%')

          Row() {
            Text('Build Number (tap 7x)').fontSize(14).fontColor($r('sys.color.ohos_id_color_text_secondary'))
            Blank()
            Text(this.status.buildNumber).fontSize(14).fontColor($r('sys.color.ohos_id_color_text_primary'))
          }
          .width('100%')
          .padding({ top: 4, bottom: 4 })
          .onClick(() => this.onBuildNumberTap())

          Row() {
            Text('Security Patch').fontSize(14).fontColor($r('sys.color.ohos_id_color_text_secondary'))
            Blank()
            Text(this.status.securityPatch).fontSize(14).fontColor($r('sys.color.ohos_id_color_text_primary'))
          }.width('100%')
        }
        .width('100%')
        .padding(16)
        .borderRadius(16)
        .backgroundColor($r('sys.color.ohos_id_color_card_bg'))

        // Preferences
        Column({ space: 12 }) {
          Text('Behavior & Windowing')
            .fontSize(16)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('sys.color.ohos_id_color_text_primary'))

          Row() {
            Column({ space: 2 }) {
              Text('Multi-task Windowing Mode').fontSize(14).fontColor($r('sys.color.ohos_id_color_text_primary'))
              Text(this.multiTaskMode ? 'Separate Recents cards per app' : 'Single-window inside ancolauncher')
                .fontSize(12)
                .fontColor($r('sys.color.ohos_id_color_text_secondary'))
            }.alignItems(HorizontalAlign.Start).layoutWeight(1)
            Toggle({ type: ToggleType.Switch, isOn: this.multiTaskMode })
              .onChange((isOn: boolean) => {
                this.multiTaskMode = isOn;
              })
          }.width('100%')

          Row({ space: 6 }) {
            Text('New App Shortcut:').fontSize(13).fontColor($r('sys.color.ohos_id_color_text_primary'))
            Blank()
            ForEach(['ask', 'always', 'never'], (mode: string) => {
              Button(mode.toUpperCase())
                .height(28)
                .fontSize(11)
                .backgroundColor(this.pinPreference === mode ? '#0A59F7' : '#888888')
                .onClick(() => {
                  this.pinPreference = mode;
                })
            })
          }.width('100%')

          if (this.devMode) {
            Row() {
              Text('Developer Mode Active').fontSize(14).fontColor('#D93025').fontWeight(FontWeight.Medium)
              Blank()
              Button('Disable')
                .height(28)
                .fontSize(11)
                .onClick(() => {
                  this.devMode = false;
                })
            }.width('100%')
          }
        }
        .width('100%')
        .padding(16)
        .borderRadius(16)
        .backgroundColor($r('sys.color.ohos_id_color_card_bg'))

        // Credits
        Column({ space: 6 }) {
          Text('Credits')
            .fontSize(16)
            .fontWeight(FontWeight.Bold)
            .fontColor($r('sys.color.ohos_id_color_text_primary'))
          Text('by ari :3 (and Gemini)')
            .fontSize(15)
            .fontWeight(FontWeight.Medium)
            .fontColor($r('sys.color.ohos_id_color_text_primary'))
          Text('TikTok/Telegram: @aripawzz')
            .fontSize(14)
            .fontColor('#0A59F7')
          Text('Stack: OpenHarmony ArkUI + NAPI, SurfaceFlinger Binder Stream, OHAudio, Android 15 AOSP Container')
            .fontSize(12)
            .fontColor($r('sys.color.ohos_id_color_text_secondary'))
            .padding({ top: 4 })
        }
        .width('100%')
        .alignItems(HorizontalAlign.Start)
        .padding(16)
        .borderRadius(16)
        .backgroundColor($r('sys.color.ohos_id_color_card_bg'))
      }
      .padding(16)
    }
    .width('100%')
    .height('100%')
    .align(Alignment.Top)
  }

  build() {
    Stack() {
      Tabs({ barPosition: BarPosition.End, index: this.currentTab }) {
        TabContent() {
          this.HomeTab()
        }.tabBar('Home')

        TabContent() {
          this.AppManagerTab()
        }.tabBar('Apps')

        TabContent() {
          this.AboutTab()
        }.tabBar('About')
      }
      .onChange((idx: number) => {
        this.currentTab = idx;
      })
      .width('100%')
      .height('100%')
      .backgroundColor($r('sys.color.ohos_id_color_background'))

      if (this.showAndroidView) {
        Stack({ alignContent: Alignment.TopEnd }) {
          XComponent({
            id: 'anco_surface',
            type: XComponentType.SURFACE,
            controller: this.xcCtrl
          })
            .onLoad(() => {
              AncoBridge.setSurfaceId(this.xcCtrl.getXComponentSurfaceId());
            })
            .onDestroy(() => {
              AncoBridge.setSurfaceId('');
            })
            .onAreaChange((_oldVal: Area, newVal: Area) => {
              if (Number(newVal.width) > 0) this.xcW = Number(newVal.width);
              if (Number(newVal.height) > 0) this.xcH = Number(newVal.height);
            })
            .onTouch((ev: TouchEvent) => {
              if (ev.touches.length > 0) {
                const t = ev.touches[0];
                const act = t.type === TouchType.Down ? 0 : (t.type === TouchType.Up ? 1 : (t.type === TouchType.Move ? 2 : 3));
                AncoBridge.sendTouch(act, t.x * 1080 / this.xcW, t.y * 2400 / this.xcH);
              }
            })
            .width('100%')
            .height('100%')
            .backgroundColor('#000000')

          Button('✕ Launcher')
            .height(30)
            .fontSize(12)
            .backgroundColor('#AA000000')
            .fontColor('#FFFFFF')
            .margin({ top: 10, right: 12 })
            .onClick(() => this.closeAndroidView())
        }
        .width('100%')
        .height('100%')
      }
    }
    .width('100%')
    .height('100%')
  }
}
