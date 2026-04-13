# Spt3D 设计原则

## 平台优先级

**WebGL2 是一等公民。**

- 移动端 WebGL2（微信小游戏）是首要目标平台
- 桌面 OpenGL ES 3.0 仅作为兼容性支持
- 所有设计决策优先考虑 WebGL2 限制

## 核心约束

WebGL2 / OpenGL ES 3.0 规范保证：
- `GL_MAX_VERTEX_ATTRIBS` 最小值为 **16**
- 顶点属性位置只能是 0-15

## 坐标系统与单位

**采用 Unity 兼容的单位体系：1 单位 = 1 米（m）。**


### 阴影参数参考

| 参数 | 位置 | 当前值 | 说明 |
|------|------|--------|------|
| 法线偏移 | `GPUDevice.cpp` PBR / 实例化着色器 | `0.02` | 沿法线方向偏移阴影坐标，防止 acne |

## 顶点属性位置分配

```
Location 0-11:  固定槽位
  0-7:   Position, Normal, UV0, Color0, Tangent, UV1, Color1, Bitangent
  8-11:  Joints0, Joints1, Weights0, Weights1

Location 12-15: 动态复用区（互斥使用）
  - 3D 实例化: i_modelCol0-2, i_color
  - 粒子系统:  a_particleAge, a_particleVelocity, a_particleSize
  - 2D 精灵:   i_positionScale, i_uvRect
  - UI/VG:     UIData0, UIData1
```

## 语义映射机制

**前端语义无限，后端槽位固定。**

```cpp
// VertexSem 枚举可以无限扩展
enum class VertexSem : uint8_t {
    // 固定属性 0-15 直接映射
    Position = 0,
    ...
    Custom3 = 15,
    
    // 语义别名 20+ 映射到动态复用区
    InstModelCol0 = 20,  // → Location 12
    ParticleAge   = 30,  // → Location 12
    InstSpritePos = 34,  // → Location 12
};

// O(1) 映射函数
inline uint8_t GetLocationForSemantic(VertexSem sem);
```

## VAO 管理策略

**VAO 与 Mesh 1:1 绑定，不使用 (Mesh, Shader) 配对缓存。**

理由：
- 避免 Draw Call 时的 Hash 查找开销
- 避免运行时创建 VAO 导致的卡顿
- 简化状态管理，防止内存泄漏

## 设计收益

| 收益 | 说明 |
|------|------|
| 极致性能 | Draw 只需 `glBindVertexArray`，零额外开销 |
| 极简代码 | 无 Shader 反射，无动态映射表 |
| 语义清晰 | 使用 `InstModelCol0` 而非 `Custom0` |
| 易于扩展 | 新增语义无需修改核心逻辑 |

## 使用约定

1. **Shader 契约**：GLSL 中 `layout(location = N)` 必须与映射函数一致
2. **互斥使用**：动态复用区的属性不可在同一 Draw Call 中混用
3. **错误容忍**：语义冲突导致画面错乱，但不会崩溃

## 法线贴图支持

**Location 4 (Tangent) 专门用于法线贴图。**

### Shader 变体

| Shader | 用途 | Tangent |
|--------|------|---------|
| `InstancedSkinned` | 实例化骨骼动画 | 不使用 |
| `InstancedSkinnedNormal` | 实例化骨骼动画 + 法线贴图 | location 4 |

### 使用方式

```cpp
// 创建带法线贴图的材质
Material mat = CreateInstancedSkinnedNormalMaterial(albedoTex, normalMapTex);

// 网格需要包含 tangent 属性
VertexLayout layout = VertexLayout::Builder()
    .addPosition()
    .addNormal()
    .addUV0()
    .addTangent()      // location 4
    .addJoints0()
    .addWeights0()
    .build();
```

### 纹理槽分配

| Unit | 用途 | Uniform |
|------|------|---------|
| 0 | 漫反射贴图 | `u_albedo` |
| 1 | 骨骼纹理 | `u_boneTex` |
| 2 | 法线贴图 | `u_normalMap` |

## glTF 多 Skin 模型支持

**glTF 模型可以有多个 skin（每个 mesh 引用不同的骨骼子集），运行时必须合并所有 IBP 才能正确蒙皮。**

### 问题背景

glTF 规范允许每个 mesh 关联不同的 `skin`，每个 skin 定义自己的 joints 列表和 inverseBindMatrices。例如 DragonSD_01 模型：

| Skin | Mesh | Joints 数量 | 说明 |
|------|------|------------|------|
| 0 | Body (部分) | 12 | 身体子集 |
| 1 | Body (主体) | 30 | 身体主网格 |
| 2 | Horn | 16 | 角 |
| 3 | Wing (部分) | 4 | 翅膀子集 |
| 4 | Wing (另一) | 2 | 翅膀另一部分 |
| 5 | Foot/Leg | ~8 | 脚/腿 |

每个 skin 的 joint 索引指向**同一个骨架的不同节点**，但 IBP 只包含该 skin 实际使用的节点。

### 正确做法

```cpp
// 合并所有 mesh 的 IBP — 不要 break!
auto* skel = skeleton.get();
skel->inverseBindMatrices.resize(skel->jointNames.size(), Mat4(1.0f));

for (auto& mr : meshResList) {
    if (!mr.ready() || mr->inverseBindPoses.empty()) continue;
    size_t count = std::min(skel->jointNames.size(), mr->inverseBindPoses.size());
    for (size_t i = 0; i < count; ++i) {
        // 跳过 identity（未使用的关节）
        if (mr->inverseBindPoses[i] != Mat4(1.0f)) {
            skel->inverseBindMatrices[i] = mr->inverseBindPoses[i];
        }
    }
}
```

### 常见错误

- ❌ **只取第一个 mesh 的 IBP + `break`**：导致其他 mesh 引用的骨骼没有正确的逆绑定矩阵
- ❌ **假设所有 mesh 有相同数量的 bones**：不同 skin 可能引用完全不同的关节子集
- ✅ **合并所有 mesh 的 IBP**：让每个骨骼获得其正确的 inverse bind pose

## 构建与运行

> **注意：以下命令使用 PowerShell 语法。不要用 `&&` 连接命令，PowerShell 不支持。**

### 桌面端 (Visual Studio / MSVC)

```powershell
# 构建
Set-Location C:\Users\ftp\WeChatProjects\spt3d\build-vs-debug
cmake --build . -config Debug -j10

# 运行
Set-Location C:\Users\ftp\WeChatProjects\spt3d
.\build-vs-debug\Debug\game.exe
```

### Web 端 (Emscripten / WebGL2)

```powershell
# 构建
Set-Location C:\Users\ftp\WeChatProjects\spt3d\build-wx
cmake --build . -j10

# 输出文件自动复制到 wxgame 目录
```

### 导出工具 (OfflineTools)

```powershell
# 配置（首次）
Set-Location C:\Users\ftp\WeChatProjects\spt3d\OfflineTools\build
cmake .. -A x64

# 构建
cmake --build . --config Release -j10

# 输出: bin\Release\spt3d-tool.exe
```
