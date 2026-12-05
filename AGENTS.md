# Floor Plan

## 游戏内图标

- 界面图标的源文件是 `src/icon_shapes.ns`。在归一化的 `[-1, 1]` 坐标内，用 `icon_disc`、`icon_stroke`、`icon_box` 等带符号距离函数（SDF）组合轮廓，保留圆角、负空间和缩小后的辨识度。轮廓通过 `cs_ui_icon` 统一做圆角挤出、灯光和抗锯齿，默认使用半粗糙黑色材质（粗糙度 0.25）。放置按钮时直接调用图集绘制函数，图标本身统一在烘焙阶段生成。
- 在 `src/icon_atlas.ns` 末尾追加图标编号并更新 `icon_total`，保持现有编号和家具图块顺序。图集每行 8 格，每格 128×128，使用透明背景。运行时用 `draw_game_icon` 或 `draw_centered_icon` 显示；按钮底色、选中状态和数字徽标可以由界面实时绘制。
- 家具图标复用场景里的圆角 SDF 几何和材质，经 `cs_furniture_icon` 烘焙，正面统一朝左下。
- 修改轮廓、材质或新增图标后，从仓库根目录执行 `~/os/ns/bin/ns run floor_plan --bake-icons`，同时更新 `res/game-icons.png`。检查新图块有透明边距，并按实际按钮尺寸确认轮廓和细节可辨认。单独导出家具图标使用 `~/os/ns/bin/ns run floor_plan --bake-furniture-icons`。


## 构建后安装到 iPhone

每次为本项目构建应用后，都要尝试把当前修改对应的 iOS 真机构建安装到用户的 iPhone 17 Pro Max（Lang’s 17 Pro Max）。单独运行 macOS 构建、测试或模拟器不能代替真机安装。

1. 用 `xcrun devicectl list devices` 找到配对的实体 iPhone，将该设备的 UDID 赋给 `FLOOR_PLAN_IPHONE_UDID`。没有可用的真机时，报告发现的设备状态。
2. 从仓库根目录运行 `~/os/ns/bin/ns project .`，让生成的 Xcode 工程包含当前 Nano Script 源码。
3. 构建签名的 iOS Release 应用。此机器上现有应用的开发团队为 `6BTW5P2GK5`，bundle ID 为 `ns.floor-plan`。使用项目现有的签名配置和 bundle ID 来原位更新手机上的应用。

```sh
xcodebuild -project bin/floor-plan.xcodeproj -scheme "floor-plan iOS" \
  -configuration Release -destination "id=$FLOOR_PLAN_IPHONE_UDID" \
  -derivedDataPath bin/ios-build -allowProvisioningUpdates \
  DEVELOPMENT_TEAM=6BTW5P2GK5 build
xcrun devicectl device install app --device "$FLOOR_PLAN_IPHONE_UDID" \
  bin/ios-build/Build/Products/Release-iphoneos/floor-plan.app
```

安装前确认 iOS 构建成功。安装后用 `xcrun devicectl device info apps --device "$FLOOR_PLAN_IPHONE_UDID" --filter "bundleIdentifier == 'ns.floor-plan'"` 核对。最终回复要说明真机安装结果，失败时说明具体阻塞。
