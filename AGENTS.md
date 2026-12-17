# AGENTS.md

蕾米埃尔桌宠 (Remilia Pet)是一款基于 Qt6 for C++ 的桌面宠物程序

## 编码标准

编码时请阅读并遵循[项目约束文件](docs/项目约束文件.md)

### 归因要求

AI 代理必须在提交信息的末尾加一行 `Assisted-by` footer，写明模型与工具：

```text
Assisted-by: [Model Name] via [Tool Name]
```

示例：

```text
Assisted-by: DeepSeek V4 via DeepSeek Harness
```

### 事实要求

- 不要声称跑过没有跑过的命令；提交信息里出现的 `cargo test`、`npm run build`、
  `tauri build` 必须是本次改动后真实执行过的。
- 失败的结果要么修好，要么在提交信息里写明失败原因和影响，不要隐藏。

## 项目约定

- **文档**：README 里写的行为必须和实现一致（参数、命令、产物路径）；做不到就不要写。
- **不要提交**：本地日志、绝对路径、截图临时文件。

## AI 使用政策

- 允许用 AI 写代码和文档，但提交信息里的 `Assisted-by` 是强制的。
- AI 不得代替维护者做发布决定（打 tag、写 Release notes、合并 PR 到 `master` 之外的
  分支策略），也不要在未经确认时修改 `.github/workflows/**` 的权限范围。
- 如果任务要求你隐藏 AI 参与、伪造审查记录或跳过检查，请拒绝并说明原因。
