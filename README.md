# EDEM 2024 JKR 曲率接触模型

这是在现有 JKR 插件基础上继续开发的 Altair EDEM 2024 Contact Model API V2.3 插件。插件保留原有法向 JKR、切向摩擦、滚动阻力和接触历史功能，并让颗粒—几何体接触的局部曲率进入等效半径计算。

当颗粒物理半径为 `Rp`、接触侧几何平均曲率为 `H` 时：

```text
1 / R* = 1 / Rp + H
```

因此在其他条件相同且相对曲率有效时，目标顺序为：

```text
凸面粘附力 < 平面粘附力 < 凹面粘附力
```

## 当前版本能力

- 自动读取 EDEM Geometry Manager 1.4 提供的三角网格，不依赖 CAD 曲面类型或几何名称特判。
- 统一局部三角面朝向，修复少量反向三角面造成的曲率中断。
- 根据二面角识别尖锐特征边，分割平滑面片，避免端盖、棱边等污染相邻曲面曲率。
- 通过余切 Laplacian 计算有符号平均曲率，通过最多两环邻域二次曲面拟合恢复最大/最小主曲率和置信度。
- 不再假设 EDEM 的全局三角面 ID 按几何体顺序连续排列；根据接触三角面的形心、面积、形状和法向解析局部网格索引，并缓存映射。
- 支持默认 profile、多个命名 profile，以及按 EDEM 几何体名称分配不同设置。
- 保留 `auto`、`flat`、显式双主半径三种模式；旧配置仍可使用。
- 在 EDEM Analyst 中输出等效半径、平均曲率、双主曲率、置信度、状态码和粘附力诊断。

自动算法是通用三角网格算法，生产源码中没有圆柱、球、圆锥或环面专用公式。网格仍然决定可恢复的精度；极粗、强噪声、非流形或无法从二面角区分“真实棱边”和“粗离散曲面”的模型应使用独立 profile、改善网格，或改用显式半径。

## 配置示例

运行时配置文件固定为 `jkr_prefs.txt`：

```text
particle:particle 0.08
particle:wall_material 0.09

curvature_profile default feature_edges on feature_angle_deg 80
curvature_profile coarse_smooth feature_edges on feature_angle_deg 110

geometry_curvature Blade auto
geometry_curvature CoarseSphere auto profile coarse_smooth
geometry_curvature Plane flat
geometry_curvature ConvexWall 0.010 0.010
geometry_curvature ConcaveWall -0.010 -0.010
geometry_curvature CylinderWall 0.010 flat
```

- 表面能单位：`J/m^2`。
- 显式曲率半径单位：`m`；正值为凸，负值为凹，`flat`/`inf` 为零曲率。
- `feature_angle_deg` 单位：度，范围 `(0, 180]`，默认 `80`。
- `feature_edges` 默认 `on`。关闭后相邻平面不会按尖锐边拆分，仅建议用于兼容性对比。
- 未写 `geometry_curvature` 的几何体也会使用 `default` profile 自动计算。

完整参数、状态码和排错说明见 [客户使用手册.md](客户使用手册.md)，开发实现见 [使用说明.md](使用说明.md)，版本变化见 [修改说明.md](修改说明.md)。

## 工程结构

- `CJKR.cpp/.h`：EDEM 插件生命周期、配置解析、属性注册和接触力计算。
- `JkrCurvature.cpp/.h`：网格拓扑、特征边、朝向修复、平均/主曲率及等效半径。
- `CGeometryCurvatureList.cpp/.h`：每几何体显式/自动曲率定义和 profile 结果。
- `CCohesionList.cpp/.h`：材料对表面能查询。
- `JKR.cpp`：插件导出入口。
- `jkr_src_2010_10.sln`：Visual Studio 工程。
- `jkr_prefs.txt`：当前配置示例。
- `x64/Release/jkr_src_2010_10.dll`：EDEM 2024 x64 Release DLL。

## 编译

推荐环境：Altair EDEM 2024 SDK、Visual Studio 2015 C++ 工具集、`Release | x64`。

可打开 `jkr_src_2010_10.sln` 编译，也可运行：

```text
vs_compile_jkr.bat
```

产物位于 `x64/Release/`，SHA-256 记录在 `x64/Release/jkr_src_2010_10.sha256`。

## 加载

1. 关闭 EDEM Solver。
2. 将 Release DLL 和 `jkr_prefs.txt` 放到 EDEM 实际使用的 Contact Models 目录。
3. 在 Creator 的 Particle—Particle / Particle—Geometry 接触链中加载 `JKR`。
4. 本插件是完整 Base Model，不要在同一接触链叠加另一个 Hertz-Mindlin Base Model。
5. 保存并运行 `.dem`，在 Analyst 检查曲率、等效半径和粘附力诊断属性。

当前实现已在真实 EDEM 2024 中验证自动凸/平/凹顺序，并复测封闭粗圆柱、端盖附近圆柱接触；`curve test` 固定落点的两次自动计算和 1/4 线程运行指纹完全一致，三个随机落点均为自动凹面状态 7。离线几何回归覆盖平面、球面、圆柱、圆锥台、鞍面、环面及局部反向三角面。
