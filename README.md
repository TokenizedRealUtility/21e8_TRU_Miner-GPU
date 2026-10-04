# 21e8_TRU_Miner

**21e8_TRU_Miner v1.0.0** is a standalone multi-GPU miner for **TRU — Tokenized Real Utility**.

It mines TRU using the network's native proof-of-work:

```text
SHA256d(header80) + 0x21E8
```

The miner is designed to run beside an existing TRU Core node. TRU Core remains authoritative for block construction, transaction selection, difficulty, reward value, chain state, and final block acceptance. `21e8_TRU_Miner` focuses on one job: searching the nonce space as efficiently as possible on one or more OpenCL GPUs.

---

## Highlights

- Standalone Linux GPU miner
- TRU-native `SHA256d(header80) + 0x21E8` proof-of-work
- Uses canonical mining work produced by TRU Core
- Multi-GPU OpenCL support
- SHA-256 midstate optimization
- 16-word rolling SHA-256 message schedule
- Per-GPU workgroup auto-tuning
- Per-GPU batch sizing
- Disjoint nonce ranges across multiple GPUs
- CPU verification of every GPU solution before submission
- Exact TRU `hash <= target` comparison
- Automatic Core registration and miner telemetry
- Automatic retry/reconnect for temporary Core busy conditions
- Live terminal dashboard
- Lifetime mining history and Block Vault
- Mature / immature mining reward tracking
- Live payout-address spendable balance
- Graceful unregister on clean shutdown
- Does not contain or require private wallet keys

---

## Architecture

`21e8_TRU_Miner` does **not** build its own blocks.

It requests canonical mining work from TRU Core:

```text
                         TRU CORE
                            |
                            | getblocktemplate
                            | browserMinerAddress
                            | browserExtraNonce
                            v
                  +-------------------+
                  | canonical header80|
                  | targetLE          |
                  | candidate block   |
                  | coinbase value    |
                  +-------------------+
                            |
                            v
                  21e8_TRU_Miner
                            |
                 OpenCL nonce search
                            |
                   CPU re-verification
                            |
                            v
                     submitblock
                            |
                            v
                         TRU CORE
                            |
                   consensus validation
```

Core remains authoritative for:

- block construction
- previous-block selection
- difficulty
- timestamp rules
- transaction selection
- coinbase construction
- block subsidy
- transaction fees
- chain state
- final block validation

This keeps the standalone miner small and reduces the risk of mining-code drift from TRU consensus.

---

## Hashing Engine

The GPU engine is optimized specifically for TRU's 80-byte proof-of-work header.

### SHA-256 midstate

The first 64 bytes of the block header do not change while searching different nonces.

Instead of recalculating that first SHA-256 compression for every nonce, `21e8_TRU_Miner` computes the SHA-256 midstate once per mining candidate.

Conceptually:

```text
Traditional per nonce:

SHA256 block #1
      +
SHA256 block #2
      +
second SHA256
      +
0x21E8


21e8_TRU_Miner:

first 64-byte midstate computed once
                 |
                 v
        SHA256 block #2
                 +
        second SHA256
                 +
             0x21E8
```

This removes a large amount of repeated work from the GPU.

### Rolling SHA-256 schedule

The OpenCL kernel uses a 16-word rolling SHA-256 message schedule instead of storing a full 64-word expanded schedule for every GPU thread.

This reduces the per-thread working set and helps limit register/private-memory pressure.

### Multi-GPU mining

Multiple selected GPUs mine the same candidate using separate nonce ranges.

Examples:

```bash
--devices all
```

```bash
--devices 0
```

```bash
--devices 0,1
```

Each GPU is tuned independently.

---

## GPU Auto-Tuning

At startup the miner benchmarks supported OpenCL workgroup sizes on each selected GPU.

Typical candidates include:

```text
64
128
256
512
```

The miner measures the actual device rather than relying on a hard-coded GPU model profile.

Example:

```text
[AUTOTUNE] GPU 0 NVIDIA TITAN V
local=128
target-batch=67108864
estimated=1134.63 MH/s

[AUTOTUNE] GPU 1 NVIDIA GeForce GTX 1080
local=512
target-batch=67108864
estimated=1081.88 MH/s
```

Actual performance depends on GPU model, clocks, driver version, thermals, power limits, and other system activity.

---

## Terminal Dashboard

Interactive terminal mode provides a live view of both the local GPU engine and TRU Core telemetry.

Example:

```text
+==============================================================================================+
|                         21E8  TRU  GPU  MINER  v1.0.0                                      |
|                    SHA256d(header80) + 0x21E8  //  TRU POWER                               |
+==============================================================================================+

  CORE 127.0.0.1:21832   v0.07.x   TIP 29408   WORK 29409 #124   LINK ONLINE
  PAYOUT TYourMiningAddress
  UPTIME 18m 42s   SESSION HASHES 2.71T   RPC RETRIES 0

  [ HASH ENGINE ]

  LIVE        2.45 GH/s
  SESSION AVG 2.42 GH/s
  CORE VIEW   2.40 GH/s

  GPU0  NVIDIA TITAN V              1.26 GH/s [########################]  WG 128
  GPU1  NVIDIA GeForce GTX 1080     1.20 GH/s [#######################-]  WG 512

  [ BLOCK VAULT // PAYOUT HISTORY ]

  LIFETIME BLOCKS      3
  THIS RUN             1
  REJECTED             0

  LIFETIME MINED       150.00030000 TRU
  MATURED MINED         50.00010000 TRU
  IMMATURE REWARDS     100.00020000 TRU
  PAYOUT SPENDABLE      50.00010000 TRU
  SESSION EARNED        50.00010000 TRU

  CURRENT WORK
  subsidy               50.00000000 TRU
  fees                   0.00010000 TRU
  candidate             50.00010000 TRU

  [ CORE TELEMETRY ]

  registerminer          REGISTERED
  reportmineractivity    REPORTING
  Core miner rate        2.40 GH/s
  Balance RPC            OK
  History RPC            OK

  [ EVENT STREAM ]

  18:31:04  BLOCK ACCEPTED h=29354
  18:30:48  Mining work recovered after Core retry
  18:29:12  GPU autotune complete; mining started

+==============================================================================================+
  21E8 ENGINE  HASHING   |   Ctrl+C graceful stop
```

Use `--plain` for traditional scrolling output.

---

## Block Vault

The dashboard separates mining history from spendable wallet balance.

### Lifetime mined

Exact active-chain mining rewards paid to the configured payout address.

The miner obtains payout history through TRU Core and counts entries Core identifies as mining rewards.

### Immature rewards

Mining rewards that have not yet reached TRU's coinbase maturity threshold.

Current TRU coinbase maturity:

```text
100 confirmations
```

### Matured mined

Historical mining rewards that reached maturity.

This is an earnings/history figure. Mature rewards may already have been spent.

### Payout spendable

The current spendable balance reported by Core for the payout address.

This excludes:

- immature coinbase outputs
- already-spent outputs

### Session earned

The exact candidate reward for blocks accepted since the current miner process started.

The value comes from Core's `coinbasevalue`, so transaction fees are included.

### Recent mined blocks

The dashboard can show recent active-chain mining rewards with:

- block height
- exact reward
- mature / immature state
- confirmation progress
- local block time
- block hash

The payout-history scan runs in the background and does **not** delay GPU mining startup.

If history RPC support is unavailable, the hashing engine continues normally.

Disable the history scan with:

```bash
--no-history
```

---

## Core Reporting

`21e8_TRU_Miner` integrates with TRU Core's miner telemetry.

### Startup

The miner registers its payout/miner address:

```text
registerminer(minerAddress)
```

### While mining

Approximately every 10 seconds it reports actual work performed:

```text
reportmineractivity(
    minerAddress,
    hashesTried,
    timeTaken
)
```

It also queries:

```text
getminerstatus(minerAddress)
```

This allows Core, the explorer, and the miner dashboard to display Core's view of miner activity and hashrate.

### Shutdown

A clean `Ctrl+C` sends:

```text
unregisterminer(minerAddress)
```

---

## Resilient Core Connection

Temporary Core conditions do not terminate the miner.

Examples include:

```text
template preflight busy; retry
template parent changed; retry
HTTP 429
HTTP 503
connection reset
connection refused
timeout
```

The miner automatically retries using a short bounded backoff.

Default retry progression begins around:

```text
100 ms
200 ms
400 ms
800 ms
1000 ms
```

The dashboard reports link state as:

```text
ONLINE
BUSY
RECONNECT
```

and keeps an RPC retry counter.

The default maximum retry delay can be changed with:

```bash
--rpc-retry-max-ms 1000
```

---

## Solution Verification

A GPU-reported winning nonce is **never submitted blindly**.

Before submission, the miner recomputes the proof-of-work on the CPU:

```text
80-byte header
      |
      v
SHA256
      |
      v
SHA256
      |
      v
+ 0x21E8
      |
      v
TRU target comparison
```

Submission requires:

```text
CPU hash == GPU hash
```

and:

```text
hash <= target
```

Only then is the candidate sent back to TRU Core.

TRU Core performs the final authoritative block validation.

---

## Security Boundary

`21e8_TRU_Miner` does not contain:

- a TRU wallet
- wallet private keys
- wallet seed material
- a chain database
- a mempool
- a consensus engine
- a coinbase builder
- a standalone block serializer

The miner needs only:

- authenticated RPC access to a TRU Core node
- a TRU payout address
- one or more supported OpenCL GPUs

The payout address is public information. The miner does **not** need the private key for the payout address.

---

## Requirements

- Linux x86-64
- TRU Core with canonical `browserWork` / `submitblock` support
- OpenCL-capable GPU and driver/runtime
- CMake 3.16+
- C++17 compiler
- OpenSSL development package
- libcurl development package
- nlohmann-json development package
- OpenCL development headers

For the complete dashboard, Core should also expose:

```text
registerminer
unregisterminer
reportmineractivity
getminerstatus
getbalance
getaddresstransactions
getblockbyheight
```

Optional telemetry/history RPC failures do not disable hashing.

---

## Debian / Ubuntu Setup

The included helper can install the common build dependencies:

```bash
./scripts/install_debian.sh
```

Or build manually.

---

## Build

```bash
cd 21e8_TRU_Miner

cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release

cmake --build build \
  -j"$(nproc)"
```

Binary:

```text
build/bin/21e8_TRU_Miner
```

---

## List GPUs

```bash
./build/bin/21e8_TRU_Miner --list-devices
```

Example:

```text
[0] NVIDIA Corporation | NVIDIA TITAN V
[1] NVIDIA Corporation | NVIDIA GeForce GTX 1080
```

---

## Mandatory GPU Self-Test

Run the self-test after building and after every miner upgrade:

```bash
./build/bin/21e8_TRU_Miner --self-test
```

Expected result:

```text
SELFTEST GPU 0 PASS
SELFTEST GPU 1 PASS
SELFTEST=PASS
```

**Do not mine if a selected GPU fails the self-test.**

The self-test compares the GPU implementation against the CPU implementation of TRUHash.

---

## Run

Example against a local TRU Core:

```bash
./build/bin/21e8_TRU_Miner \
  --node 127.0.0.1 \
  --port 21832 \
  --cookie "$HOME/.tru/rpc-cookie-21832" \
  --mineraddr YOUR_TRU_PAYOUT_ADDRESS \
  --devices all
```

Replace:

```text
YOUR_TRU_PAYOUT_ADDRESS
```

with the TRU address where block rewards should be paid.

### One GPU

```bash
--devices 0
```

### Selected GPUs

```bash
--devices 0,1
```

### All GPUs

```bash
--devices all
```

### Plain terminal output

```bash
--plain
```

### Disable lifetime history

```bash
--no-history
```

### Set maximum Core retry delay

```bash
--rpc-retry-max-ms 1000
```

---

## Example Accepted Block

When a valid block is found:

```text
FOUND height=29302
nonce=1678117077
hash=a96e23b016e6db1aef51ac6e58a1d934bd0a9b1e7cfdb7c8acfa580000000000
submitting...

SUBMIT
{
  "status":"accepted",
  "message":"Block accepted",
  "hash":"a96e23b016e6db1aef51ac6e58a1d934bd0a9b1e7cfdb7c8acfa580000000000"
}
```

The important final authority is always TRU Core's block acceptance result.

---

## Performance

The miner was developed and tested with NVIDIA OpenCL hardware including:

- NVIDIA TITAN V
- NVIDIA GeForce GTX 1080

Development testing with those two GPUs together demonstrated multi-gigahash-per-second TRUHash throughput.

Actual hashrate varies significantly with:

- GPU architecture
- GPU count
- clock speeds
- driver version
- thermal conditions
- power limits
- PCIe/system load
- other GPU workloads

Reported benchmark values should not be treated as guaranteed performance.

---

## Operational Recommendations

For reliable mining:

1. Run a fully synchronized TRU Core node.
2. Keep RPC bound to localhost unless remote access is explicitly secured.
3. Run `--self-test` before production mining.
4. Use a dedicated TRU payout address when per-rig accounting is desired.
5. Monitor GPU temperature and power externally.
6. Use `Ctrl+C` for graceful shutdown so the miner can unregister from Core.
7. Keep a known-good previous miner binary when upgrading.
8. Do not expose the TRU Core RPC cookie publicly.

---

## Version

```text
21e8_TRU_Miner v1.0.0
```

First public GitHub release of the standalone TRU GPU miner.

Core concepts included in v1.0.0:

- optimized OpenCL TRUHash engine
- SHA-256 midstate
- rolling message schedule
- multi-GPU nonce search
- GPU auto-tuning
- CPU solution verification
- canonical Core mining work
- miner registration and telemetry
- resilient RPC retry/reconnect
- live dashboard
- payout balance
- active-chain mining history
- mature / immature reward accounting
- background Block Vault history scan

---

## TRU

**TRU — Tokenized Real Utility**

Proof-of-work Layer 1 blockchain.

```text
PoW: SHA256d(header80) + 0x21E8
```

Project information:

- Website: https://tokenizedrealutility.com/
- Telegram: https://t.me/TRUBLOC
