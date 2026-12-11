我尝试做求生之路2的255骨骼mod，发现好像没有办法做到同时使用l4n survivor和255骨骼的模型，原因大概是扩容骨骼数量之后没有合适的函数让占位模型切换到255骨骼模型，于是我与ai制作了这个l4n的插件，新增了一个函数，实现了切换到指定模型的命令。然后我又发现开启l4n_bonesetup_patch 1会因为游戏清理缓存读到空指针崩溃，那就很暴力地，告诉ai遇到空指针就跳过，写出了另一个dll。试了一整场本地4人战役，崩溃确实解决了。我不是很懂代码，以下是ai写的说明：

# L4N Model Select

Windows x86 插件，用于在 Left 4 Dead 2 的 L4N Survivor 模型列表中选择受支持的 255 骨模型。

- **L4NModelSelect** 在游戏内提供模型选择命令，并接入配套的 EVO 模型加载功能。
- **BoneCacheGuard** 针对已验证的本地服务端版本，处理特定的骨骼缓存异常。

## 安装

1. 安装 L4N 和 L4D2Evolved，再安装能配合这套插件使用的模型包。
2. 将发行 ZIP 里的 `bin` 合并到 `Left 4 Dead 2` 游戏根目录。
3. 进入地图，启用 L4N Survivor，从模型列表选择已安装的模型。控制台命令 `l4nsurvivor_select` 可以列出可选择的模型。

原测试环境使用 L4N 2.58.0 x86、指定的 EVO 模型模块，并设置了 `l4n_bonesetup_patch 1`。插件会核验相关模块的构建版本，更新 L4N、EVO 或游戏后请重新验证。

| 前置模块 | 实测构建的 SHA-256 |
| --- | --- |
| `left4neko.dll` | `9cf19a498c1bb23fa0f3ff8aa8dcc4221edfe37240340bed70a9cf738617c0be` |
| `L4d2evomodel.dll` | `bab2f05fb69b9dceb13d39b1498457ecaecdd752bf6574a7d30e53c53367e5f3` |

## 构建

构建需要 MSVC x86 工具集，并从游戏安装目录的 `bin/neko/plugins` 读取 L4N SDK 的 `l4n_plugin.h`。把下面的路径替换成自己的游戏目录，在仓库根目录执行。

~~~powershell
$gameDir = 'D:/SteamLibrary/steamapps/common/Left 4 Dead 2'
.\L4NModelSelect\Build.ps1 -GameDirectory $gameDir -Verify
.\BoneCacheGuard\Build.ps1 -GameDirectory $gameDir
~~~

验证步骤会读取本机安装的对应模块。编译生成的 DLL 位于各自的源码目录。

## v1.0.0 发行附件

| 文件 | SHA-256 |
| --- | --- |
| `L4NModelSelect.dll` | `7b254edfaa3c0868d9d6544cbe9583095acb6c65cbd54fc5602c899c46f5a0e0` |
| `BoneCacheGuard.dll` | `4e722606e2134dd7c22590489bfc27c4a97fe5b016328630bfb90333dfe4d1c8` |

如果你有更好的意见，比如不用加任何插件也能让l4n完美处理255骨骼而不崩溃，欢迎提交issue
