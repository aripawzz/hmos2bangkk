import UIAbility from '@ohos.app.ability.UIAbility';
import Want from '@ohos.app.ability.Want';
import AbilityConstant from '@ohos.app.ability.AbilityConstant';
import window from '@ohos.window';

export default class EntryAbility extends UIAbility {
  onCreate(want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    AppStorage.setOrCreate('ancoAbilityContext', this.context);
    AppStorage.setOrCreate('isForeground', true);
    if (want.parameters && want.parameters['targetPackage']) {
      AppStorage.setOrCreate('pendingLaunchPkg', String(want.parameters['targetPackage']));
    }
  }

  onNewWant(want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    if (want.parameters && want.parameters['targetPackage']) {
      AppStorage.setOrCreate('pendingLaunchPkg', String(want.parameters['targetPackage']));
    }
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/Index', (err) => {
      if (err.code) {
        console.error('Failed to load Index: ' + JSON.stringify(err));
      }
    });
  }

  onForeground(): void {
    AppStorage.setOrCreate('isForeground', true);
  }

  onBackground(): void {
    AppStorage.setOrCreate('isForeground', false);
  }
}
