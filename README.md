# EDEM 2024 JKR Curvature Contact Model

这是一个基于现有 EDEM JKR 接触模型继续开发的 EDEM 2024 颗粒-几何体接触插件。插件可从三角网格自动估算几何体在接触位置的带符号平均曲率，并据此修正 JKR 有效半径和粘附力。

目标关系为：

`凸面粘附力 < 平面粘附力 < 凹面粘附力`

## 主要功能

- 保留原有 JKR 接触、摩擦、滚动阻力和粘结判定逻辑。
- 自动从相邻三角面法向变化估算局部带符号曲率。
- 支持按几何体名称配置自动曲率、平面和两个主曲率半径。
- 支持正曲率凸面和负曲率凹面。
- 自动曲率不可用时安全回退到原有平面处理。
- 提供诊断自定义属性，便于在 EDEM Analyst 中检查曲率状态和有效半径。

颗粒半径为 `Rp`、几何体带符号曲率为 `H` 时，有效半径按下式计算：

```text
1 / R* = 1 / Rp + H
```

例如 `Rp = 5 mm`、几何体曲率半径绝对值为 `10 mm`：

| 接触面 | H (1/m) | R* (mm) | 粘附趋势 |
| --- | ---: | ---: | --- |
| 凸面 | +100 | 3.333 | 最小 |
| 平面 | 0 | 5.000 | 居中 |
| 凹面 | -100 | 10.000 | 最大 |

## 工程结构

- `CJKR.cpp/.h`：EDEM 插件入口、参数注册和接触计算。
- `JKR.cpp`：JKR 法向接触模型计算。
- `JkrCurvature.cpp/.h`：曲率模式解析、有效半径和诊断逻辑。
- `CGeometryCurvatureList.cpp/.h`：几何体三角网格邻接关系与自动曲率估算。
- `CCohesionList.cpp/.h`：原有粘结状态管理。
- `jkr_prefs.txt`：运行时模型参数与几何体曲率配置。
- `jkr_src_2010_10.sln`：Visual Studio 工程入口。
- `x64/Release/jkr_src_2010_10.dll`：已编译的 64 位发布 DLL。

## 曲率配置

在 `jkr_prefs.txt` 中按几何体名称配置。典型配置形式如下：

```text
geometry_curvature Blade auto
geometry_curvature ConvexWall 0.010 0.010
geometry_curvature Plane flat
geometry_curvature ConcaveWall -0.010 -0.010
geometry_curvature CylinderWall 0.010 flat
```

`auto` 模式使用三角网格自动估算；两个半径分别表示局部两个主方向的带符号曲率半径，`flat` 表示该方向曲率为零。明确配置的几何体规则优先于自动估算。最终用户请阅读 [客户使用手册.md](客户使用手册.md)，开发与实现细节见 [使用说明.md](使用说明.md) 和 [修改说明.md](修改说明.md)。

## 编译

推荐环境：

- Altair EDEM 2024 API
- Visual Studio 2015 工具集（与当前工程保持一致）
- x64 Release

打开 `jkr_src_2010_10.sln` 后选择 `Release | x64` 编译，也可以运行 `vs_compile_jkr.bat`。编译产物输出到 `x64/Release/`。

## EDEM 加载

1. 将 `x64/Release/jkr_src_2010_10.dll` 与 `jkr_prefs.txt` 放在 EDEM 可访问的位置。
2. 在 EDEM Creator 的 Physics 中添加该颗粒-几何体接触模型。
3. 确保几何体名称与 `jkr_prefs.txt` 中的规则一致。
4. 运行仿真，并在 Analyst 中查看粘附力、曲率状态、局部曲率和有效半径诊断属性。

当前发布 DLL 的 SHA-256：

```text
E3F2731E4CFC4D6B4144B7A4D810CEF5291BBBE9B1B6A92BC0E2936DD0101B8A
```
