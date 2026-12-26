import { AncoBridge } from '../entryability/AncoBridge';

@Entry
@Component
struct AndroidWindow {
  @StorageLink('multiTaskForeground') isForeground: boolean = true;
  @StorageLink('multiTaskPkg') currentPkg: string = '';
  private xcCtrl: XComponentController = new XComponentController();
  private xcW: number = 360;
  private xcH: number = 800;

  onPageShow(): void {
    AncoBridge.setStreamActive(true);
  }

  onPageHide(): void {
    AncoBridge.setStreamActive(false);
  }

  onBackPress(): boolean {
    if (this.isForeground) {
      AncoBridge.sendBack();
      return true;
    }
    return false;
  }

  build() {
    Stack({ alignContent: Alignment.TopEnd }) {
      XComponent({
        id: 'anco_surface_multi',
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
    }
    .width('100%')
    .height('100%')
  }
}
