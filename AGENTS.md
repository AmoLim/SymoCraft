# Symocraft Agent Guide

## Project
Windows x64 single-player voxel game, using C++20, MSVC, CMake/Ninja and SDL3.
The default game renderer is D3D12. Vulkan is an explicit opt-in backend;
legacy OpenGL 4.6 remains a transition path. CPU physics belongs to
`game/modules/physics` and is consumed by simulation.

## 分工
用户负责游戏方向、开发进度和验收，决定优先级、里程碑及何时推进。
Agent 负责 OpenSpec、实施和技术验证。在授权范围内执行任务，报告实际进展、
检查结果、未测项与风险。不自行设置里程碑、编代号、决定排期或代替用户验收。
变更名用描述工作的 kebab-case 短语。保留历史标识，技术任务按依赖组织。

## Build And Run
Use an initialized x64 Visual Studio 2026 developer terminal with MSVC tools
14.51.36231 and Windows SDK 10.0.28000.0. Use a fresh directory when changing
compilers or SDKs; retain old caches and results:
`cmake --preset windows-debug -B out/build/msvc51-sdk28000-debug`
`cmake --build out/build/msvc51-sdk28000-debug`
`ctest --test-dir out/build/msvc51-sdk28000-debug --output-on-failure --no-tests=error`
Run `out/build/msvc51-sdk28000-debug/bin/SymoCraft.exe`.
For ordinary terminals, use
`python scripts/build.py --configuration Debug --build-directory out/build/msvc51-sdk28000-debug`
with `--clion-path` or `CLION_HOME`. See `scripts/README.md` for prerequisites.
CPU-only uses a separate build directory and `-DSYMOCRAFT_CPU_ONLY=ON`.
The build sets `_ITERATOR_DEBUG_LEVEL=0` for all Debug C++ targets while retaining
the Debug CRT and debug information. Use fresh directories and rebuild the full
dependency closure; do not mix old level-2 objects or libraries with this ABI.
D3D12 is explicitly enabled by the standard Debug/Release game presets, including
when reconfiguring old caches. Custom configurations can override it with
`-DSYMOCRAFT_RENDER_D3D12=OFF`; use `--renderer opengl` for the retained GL path.

## Ownership And Workflow
Production code belongs in `game/modules/` and `game/app/`; tests in `test/`.
The old independent benchmark is retired; use bounded game profiling scenarios
and external Tracy/RenderDoc. Respect CMake module boundaries.
Automation uses Python 3.10+ and the standard library. Do not add PowerShell
business logic or move native production logic into Python.
Keep planning and specifications in `docs/openspec/`. Current behavior belongs in
`specs/`, proposed changes and their technical tasks in `changes/<change>/`.
Use only the selected schema's artifacts by default. Keep decisions and necessary
technical checks in the proposal or design and task list. Report results in chat.
Do not generate extra reports, indexes, status ledgers or Git plans.
Preserve existing dirty changes, personal journals, Obsidian settings, archives,
immutable evidence bytes and historical commands/results. Do not fill human verification checkboxes or delete residual
files without confirmation. Missing spec coverage does not imply missing code.

## OpenSpec
The only planning directory is `docs/openspec/`; planning root is `docs`, while
the code root remains this project. Use `python tools/openspec/run.py <arguments>`
from the project root (use its absolute path from another directory). Generated
skill examples using `openspec` must also use this entry, or explicitly run in docs.
Native `actionContext.allowedEditRoots` lists docs only; never rewrite it to fake
code authorization. Before apply, independently confirm this turn's code-root scope.
Default `symocraft-lite` keeps short design and tasks in proposal.md; complex work
uses `symocraft-full` and tasks.md. No behavior change uses `skip_specs: true`.
Generated skills stay in root `.agents/skills`; refresh through the wrapper's
`update` command, not by hand or by creating docs/.agents or another openspec root.
Before real sync/archive, confirm current authority, applicable checks and approvals;
CLI status/validate and checked tasks do not prove runtime correctness or acceptance.

## OpenSpec 变更与工作树
本项目实行**一个 change 对应一个负责维护它的分支和工作树**。

- 开工前用 `git worktree list`、`git status` 和目标工作树内的
  `python tools/openspec/run.py list --json` 核对分支、目录、未提交改动和规划根。
  优先复用同名工作树。其他分支继承的同名目录只作参考。归属不清时先核实，避免两处同时修改。
- 新 change 默认从 `main` 的已提交版本创建同名分支和工作树，再在其中 propose。
  若依赖尚未合入的变更，核对起点包含的改动，在提案中说明依赖和接口。
  不在 `main` 先提交提案再逐次 cherry-pick 到实施分支。
- 在归属工作树内完成提案、修订、实施、验证及获准的同步与归档。
  需求变化时在原处用 `openspec-update-change` 修订受影响的提案、设计、增量规格和任务，
  重新核对实施进度并运行 `python tools/openspec/run.py validate <change> --strict`。
- 并行试验只回传结果，由归属工作树统一更新规划和任务。可独立交付的通用能力单独提案，
  使用方只描述所需接口和本功能的行为。多个变更涉及同一需求时，先核对各自增量和依赖顺序，
  在同步或归档前重读最新规格并解决冲突。

## Proposal 前的规格预读
Every proposing or materially revising Agent, including delegated Agents, must:
1. Reread this file and `docs/openspec/config.yaml`. Obtain current
   proposal instructions for the change through the project entry.
2. Inventory and read ALL current specs in full, including scenarios. An empty or
   partial baseline is not proof that the project has no other existing behavior.
3. Read related active changes and check for overlap and dependencies.
4. Identify added/modified/no behavior changes, reuse capability paths, and briefly
   link the basis in proposal. Do not create a reading report or read-specs artifact.
5. Report unreadable materials or design-blocking conflicts; reread affected content
   after concurrent specification edits. Another Agent's summary is not prereading.

## Git Rules
Commit, push, merge, PR, tags and history rewrites require current authorization;
old batch approvals never carry forward. Use the current request for scope.
Group complete intentions and dependencies, not folders or arbitrary counts.
Inspect the exact staged diff; do not blindly stage the whole worktree or include
new concurrent changes. Keep user changes and secrets/private state protected.
Report unrun checks as unrun; historical results do not prove current validation
or intermediate commits. Do not change global Git configuration, credentials,
hooks or normalize the whole repository's line endings without authorization.
Keep required inputs visible in ignore rules and frozen bytes unchanged.
Commit messages follow `type(scope): Chinese description`.
