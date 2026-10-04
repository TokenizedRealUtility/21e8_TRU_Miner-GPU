# 21e8_TRU_Miner v0.1.4 — verification report

## Scope

v0.1.4 addresses the v0.1.3 startup stall caused by the synchronous `getaddresstransactions` lifetime-history scan. The history scan now runs asynchronously and is launched only after initial work retrieval and GPU autotune. Hashing, submission, telemetry, balance reporting and transient-RPC retry behavior are otherwise retained.

## Static release checks

- `VERSION` = `0.1.4`
- CMake project version = `0.1.4`
- help/banner/dashboard version = `v0.1.4`
- source contains `std::async(std::launch::async, ...)` for payout history
- history launch occurs after `GPU autotune complete; mining started`
- main mining loop polls history completion without blocking
- history failure leaves mining enabled and switches to telemetry fallback
- `--no-history` remains supported

## Hash kernel preservation

The embedded OpenCL kernel in v0.1.4 is byte-for-byte identical to v0.1.3. No SHA256d, `+0x21E8`, target-comparison, nonce partitioning, OpenCL workgroup, or GPU batch logic was changed.

## Background history behavior

The background worker owns a separate `RpcClient` and returns a detached `HistoryScanResult`; it does not mutate dashboard/mining state from the worker thread. The main mining thread polls the future and applies the result only after it becomes ready.

If a block is accepted while the historical scan is still running, the completed history snapshot is merged with accepted blocks recorded in the current miner session so a newly found block is not lost from the Block Vault.

The history RPC retains its 60-second timeout because older Core builds may walk active-chain history. That timeout no longer blocks mining startup. A Ctrl+C issued while the background history request is still active may wait for that request to finish before the process fully exits because the `std::future` owns an asynchronous task.

## Environment limitation

The artifact environment does not provide the OpenCL and nlohmann-json development headers needed for a full host executable build. The user's Linux mining machine remains the final compile and `--self-test` gate. The embedded OpenCL kernel was independently syntax-checked as OpenCL C 1.2.

## Executed artifact checks

- `KERNEL_UNCHANGED=PASS`
- v0.1.3/v0.1.4 embedded kernel SHA-256: `8dc7bd82d0a940472f62685747d5bf68842607dd2a509818349a6ace836a0bd7`
- `KERNEL_CLANG_SYNTAX=PASS` (OpenCL C 1.2)
- version help/banner checks: PASS
- async history path presence: PASS
- autotune-before-history launch ordering: PASS
- synchronous startup `loadMiningHistory(rpc,opt.minerAddr,st)` path absent: PASS
