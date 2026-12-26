import UIAbility from '@ohos.app.ability.UIAbility';
import Want from '@ohos.app.ability.Want';
import AbilityConstant from '@ohos.app.ability.AbilityConstant';
import window from '@ohos.window';
import { AncoBridge } from '../entryability/AncoBridge';

export default class AndroidAppAbility extends UIAbility {
  private targetPkg: string = '';

  onCreate(want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    if (want.parameters && want.parameters['targetPackage']) {
      this.targetPkg = String(want.parameters['targetPackage']);
    }
    AppStorage.setOrCreate('multiTaskPkg', this.targetPkg);
    AppStorage.setOrCreate('multiTaskForeground', true);
  }

  onNewWant(want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    if (want.parameters && want.parameters['targetPackage']) {
      this.targetPkg = String(want.parameters['targetPackage']);
      AppStorage.setOrCreate('multiTaskPkg', this.targetPkg);
      AncoBridge.launchApp(this.targetPkg);
    }
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/AndroidWindow', () => {
      if (this.targetPkg) {
        AncoBridge.launchApp(this.targetPkg);
      }
    });
  }

  onForeground(): void {
    AppStorage.setOrCreate('multiTaskForeground', true);
    AncoBridge.setStreamActive(true);
    if (this.targetPkg) {
      AncoBridge.launchApp(this.targetPkg);
    }
  }

  onBackground(): void {
    AppStorage.setOrCreate('multiTaskForeground', false);
    AncoBridge.setStreamActive(false);
  }
}
