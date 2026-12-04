# Floor Plan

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
