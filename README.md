![Brilliance](docs/img/banner.png)

# Brilliance

A native Windows 11 distribution of [Radiance](https://codeberg.org/StillDeadcode/radiance), the C++/HIP
LLM inference engine, for AMD Radeon AI PRO R9700 cards (RDNA4, `gfx1201`): no WSL, no Linux, no Docker.
It serves Radiance's HTTP API: OpenAI-style Chat Completions and Responses, and Anthropic-style Messages.
A client that lets you set its base URL and model name can use it ([Connect a client](#connect-a-client));
Open WebUI and OpenCode tool round trips were checked on Qwen3.8-27B.

**This is a new fork, based on Radiance 2.6:** upstream's `v2.6.0` release (`63965a4e`,
2026-12-05) and its docs commit (`9daa52a9`), with the Windows port on top. It is not a continuation of Brilliance 0.2.2's code. It keeps upstream's YAML
configuration and model implementations; the port adds a Windows device backend and platform layer, and
some of upstream's features work differently on Windows or not at all ([Feature parity](#feature-parity)).
Plugins are built for Windows from a source build's SDK.

- **The new home** is [github.com/adamczhang/Brilliance](https://github.com/adamczhang/Brilliance).
- **Brilliance 0.2.2 is archived** at its original address,
  [codeberg.org/Dad_Vibes/Brilliance](https://codeberg.org/Dad_Vibes/Brilliance). Its `.rad` containers do
  not load in this version ([from 0.2.2](#from-brilliance-022);
  [deprecated and unsupported models](#deprecated-and-unsupported-models)).
- **Brilliance 0.4.0 is this fork's current release: Radiance 2.6 underneath, and Qwen4-35B-A3B on
  one and two cards.** Qwen4-35B-A3B runs as a preview on one card with the DFlash2 or MTP drafter
  (`qwen4-35b-1card-df2`, `qwen4-35b-1card-mtp`) and on two cards in three containers. Expert
  pools in pinned host memory that nothing writes after the load are allocated non-coherent, which
  the cards read faster (`host-pool-noncoherent`, on by default), and the startup report measures
  what each card's host link carries (`link-probe`). Four four-card profiles gain `-b32` variants
  that keep the fourth card's memory lower. LTX-2.5's published container loads again. The package
  is built with ROCm 10.2.0 (HIP 7.17), on Radiance 2.6.0. The package,
  `Brilliance-0.4.0-<sha>-win64.zip`, is on the [v0.4.0 release page](https://github.com/adamczhang/Brilliance/releases/tag/v0.4.0); its
  release candidate, [0.4.0-rc1](https://github.com/adamczhang/Brilliance/releases/tag/v0.4.0-rc1), and the previous release,
  [0.3.4](https://github.com/adamczhang/Brilliance/releases/tag/v0.3.4), stay on their release pages.
  0.3.0 was the first stable release, after five alpha previews (0.3.0-alpha.1 was the first
  public release).
  Stable means the release gates passed on the tested hardware; it does not make every model or
  feature qualified. What is qualified, what is a preview and what is not supported is listed below
  and in [win/SUPPORT.md](win/SUPPORT.md).

Upstream's own README is kept unchanged as [RADIANCE-README.md](RADIANCE-README.md).

## Unreleased changes since 0.4.0

These are on `main`, not in the 0.4.0 package; a [source build](#building-from-source) of `main` has
them.

- **Nemotron 3.5 Rerank 8B can be fetched.** `nemotron-rerank-1card` names its model in a fetch
  line, so `.\serve.ps1 nemotron-rerank-1card -Fetch -Bus <bus>` fetches NVIDIA's safetensors
  folder as it ships and serves it ([Get a model](#3-get-a-model)). [PREVIEW.md](win/PREVIEW.md) has
  a new section, "Reranking (Nemotron 3.5 Rerank 8B)": the fetch, text and picture requests, the
  response and the limits. With the 0.4.0 package, add the line
  `# brilliance-fetch: nvidia/Nemotron-3.5-Rerank-8B-BF16 f88f8d9104726747791283ab156d2fcdb29e90a7`
  to `profiles\nemotron-rerank-1card.yaml`, or fetch the folder with `libexec\brilliance\hfget.ps1`
  and pass `-Model <the folder>`.
- **GLM-5.3-Flash has `-b32` variants:** `glm53-flash-4card-b32` and `glm53-flash-4card-ppc-b32`
  keep the fourth card in the startup report about 1 GiB lighter, as the other `-b32` variants do.
  The default GLM profiles are unchanged.
- **SUPPORT.md's Hy4-flash u4 four-card row** gives 0.4.0's measured figures and points to the
  ROCm 10.2 known issue.
- **A test-only fix** to `ppc_ctl_test`, a source-build host test, which could fail depending on the
  order its threads started. Nothing in the package changes.

## How you use it

- **Brilliance is an API server.** You start it on a model, then connect an app or agent to it: its
  OpenAI-style base URL is `http://<host>:<port>/v1` and its Anthropic-style base URL is
  `http://<host>:<port>` ([Connect a client](#connect-a-client)).
- **Its dashboard, at `http://<host>:<port>/` in a browser, is for watching it:** each model's
  Monitoring tab has its speed, requests, sessions and details. A model's **Sandbox** tab is for a
  quick check that the model works: Start and Stop load and unload it (from a browser on the
  server's own machine), and a plain chat box streams its replies. It keeps nothing. Start holds the
  model until Stop: a request for another model that needs its cards is refused meanwhile, rather
  than moving it. From another
  machine, a server without an API key shows every model's own pages and Sandbox (not the
  overview), and its chat works with a model that is loaded.
- **For everyday chat in a browser, use Open WebUI; for coding, OpenCode.** Both connect as in
  [Connect a client](#connect-a-client).

## Status

Release 0.4.0. What is qualified on Windows today, from [win/SUPPORT.md](win/SUPPORT.md):

- **One card:** Qwen3.8-27B (IQ4R-L-V4 qualified, IQ8R-V4 soak-clean); Gemma 4 31B a4 and Gemma 4
  12B i8g, qualified (chat, tools, pictures and video; audio too on the 12B).
- **MiniCPM5-2B IQ8R on one card** is qualified for the local first run and tested text and tool
  APIs. Cancelling an active decode is unverified. CPU serving with drafting off is preview.
  [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification)
- **Inkling 2 Mini on one card** runs as a preview in the form radiance 2.3.0 serves (IQR-V4
  experts, DFlash2 drafting): chat, Responses and Messages, whole and streamed, tool calls and a
  picture pass the API checks on Windows; not soaked. 0.3.1's two
  Inkling 2 containers and their profiles no longer load
  ([deprecated and unsupported models](#deprecated-and-unsupported-models)).
- **Two cards:** soak-clean when the weights fit the cards (Qwen3.8-27B IQ8R-V4); Qwen3.6-35B-A3B
  IQ8R qualified, every expert on the cards. DeepSeek-V4.1-Flash-1017 runs as a preview with the experts
  that do not fit held in host memory, matching four cards in distribution within a measured numeric
  tolerance ([known issue 14](win/SUPPORT.md#known-issues)): with one process a card
  (`deepseek41-2card`, every off-card expert pinned and staged to the cards for prefill) about
  27.3 tokens/s decode and 1,330-1,510 tokens/s prefill; in one process (`deepseek41-2card-oneproc`,
  for machines that cannot admit one process a card) about 23.8 and 143-148.
- **Qwen4-35B-A3B** (new in 0.4.0, Radiance 2.5 and 2.6) runs as a preview on one card with the DFlash2
  drafter (`qwen4-35b-1card-df2`) or its MTP head (`qwen4-35b-1card-mtp`), and on two cards in
  three containers (`qwen4-35b-iq8r-2card`, `qwen4-35b-iq8r-df2-2card`, `qwen4-35b-iq4r-2card`):
  text and tools, not soaked.
- **Four cards:** Qwen3.8-Flash-Next IQR-V4, supported with every expert on the cards. Long-run
  stability is unproven on the current profile; its stops are bounded without CPU load beside
  them, and a stop beside a large build is untested.
  DeepSeek-V4.1-Flash-1017 (the stock UD-IQ1_S container) runs as a preview with every routed
  expert on the cards.
- **Hy4-flash IQR-V4 u3** runs as a preview on four cards with every routed expert on the cards, and
  on two cards with the experts that do not fit held in host memory (text and tools; DFly2 drafting).
  **u4**, the lowest-KL file, runs as a preview with the same layouts: about 157 tokens/s combined
  decode on four cards, as u3; 28.7 on two cards (one sequence), against 47.3 for u3's `hy4-2card`,
  the faster profile on two cards.
- **ERNIE-5.5-Flash-Preview** (IQ8R trunk, MXFP4 experts) runs as a preview on four cards (TP4),
  the experts that do not fit held in host memory: text, thinking, tools and streaming pass;
  on 0.3.4, about 18.5 tokens/s decode and 750-760 tokens/s prefill in one process (`ernie55-4card`),
  and about 26.8 and 1,050 with one process a card (`ernie55-4card-ppc`), the decode-hot experts kept
  on the cards (0.4.0's figures come with its speed check). Two cards have no profile.
- **GLM-5.3-Flash IQR-V4** runs as a preview on four cards (TP4): with one process a card
  (`glm53-flash-4card-ppc`) about 18 tokens/s decode and 900 tokens/s prefill, every off-card
  expert pinned and the decode-hot ones on the cards; in one process (`glm53-flash-4card`, which also
  takes pictures) about 10.5 and 525.
- **Qwen3.8-Flash-Next IQR-V4 on one card** runs as a preview, the experts that do not fit held in a
  pinned host pool: about 63 tokens/s combined decode, not faster with more requests at once.
- **Model switching on one card** by parking, with HIP virtual memory.
- **Embeddings** (`/v1/embeddings`) with EmbeddingGemma 2.
- **Transcription and realtime** (`/v1/audio/transcriptions`, `/v1/realtime`) with Qwen3-ASR 1.7B, and
  **rerank** (`/rerank`, `/v1/rerank`) with Nemotron 3.5 Rerank 8B, each on one card. Nemotron is
  NVIDIA's safetensors folder as it ships, fetched with `-Fetch`
  ([PREVIEW.md](win/PREVIEW.md), "Reranking").
- **Image generation** (`/v1/images/generations`) with SDXL base 1.0 and Qwen-Image 2.1 IQ8R, each
  on one card. Qwen-Image's edits work for most seeds ([known issue 13](win/SUPPORT.md#known-issues)),
  and its licence allows research and evaluation only.
- **Video generation** with LTX-2.5 distilled IQ8R on one card is qualified for standalone jobs
  with Windows Media Foundation H.264 (`h264_mf`). [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification)
- **Clients:** Open WebUI and OpenCode pass their tool round trips.

The main known issues ([all of them](win/SUPPORT.md#known-issues)):

- **Flash-Next on two cards loses a write now and then** with its production settings, where experts are
  read from host memory. A lost block is re-sent and the step completes, at about 4% of single-stream
  decode; one that cannot be recovered stops the server, which exits with status 70. Flash-Next on two
  cards is Supported. Long-run stability is unproven on the current profile. Profile: `flashnext-2card`.
- **Flash-Next's output can change when requests share a step:** identical requests sent together can get
  different next-token distributions. On the tested prompts this came from rounding, not wrong data, as
  upstream documents for batched requests. Compare repeats of one request from the same cache state: in
  the two-card checks, a long prompt sent again and resumed from the prefix cache changed its
  reasoning text, with the same final answer.
- **AMD AMF encoding (`h264_amf`) is not yet qualified** for LTX-2.5 distilled IQ8R. The qualified
  path uses `BRILLIANCE_H264_ENCODER=h264_mf`. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification)
- **The Sandbox fleet is preview.** Switching to LTX on one card produced a VRAM-admission 503.
  LTX served a video when loaded first in a fresh Sandbox. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification)
- **Speech synthesis (TTS) is not supported** in 0.4.0, and **music generation is not served**:
  `/v1/audio/speech`, which both use, answers 501, "not supported in this build", for every model.
  A request for something the loaded model does not do (chat on an image model, say) answers 501 with the
  reason. A path the server does not have answers 404, and a missing key or a malformed request is refused
  before any model sees it.

## Installation

### 1. Requirements

Check your hardware before you download anything:

| Your hardware | What this package does |
|---|---|
| AMD Radeon AI PRO R9700 (`gfx1201`, 32 GB) | The card it is built for and tested on. What each model does on one, two or four of them is in [Supported models](#supported-models). |
| AMD Radeon RX 9070 family (`gfx1201`) | The same GPU code target, so the package can start on these cards, but **Not run**: no model has been checked on one. They have 16 GB or less, which the 17.42 GiB starter model does not fit on one card. |
| Other AMD GPUs (RDNA4 `gfx1200`, RDNA3 `gfx11xx`, Strix Halo `gfx1151`, older), NVIDIA or Intel | **Not supported** by this package: it carries GPU code for `gfx1201` only. Upstream Radiance serves several of these AMD targets on Linux. |
| No usable GPU | The same package serves a small model on the CPU with `.\serve.ps1 <profile> -Cpu`. MiniCPM5-2B IQ8R is **preview** with drafting off. Expect a fraction of a card's speed. A CPU-only package can be built from source. [Serving on the CPU](#serving-on-the-cpu) |

- **Windows 11.**
- **The AMD Adrenalin driver 32.0.32029.2010** (Adrenalin 26.11.2), the version it was tested on. Later
  drivers have not been checked; if one misbehaves, report it with its version ([Getting help](#getting-help)).
- **Memory.**
  - One card holds Qwen3.8-27B IQ4R-L-V4 (a 17.42 GiB file). IQ8R-V4 on one card (26.67 GiB of weights)
    leaves about 3 GiB of KV cache.
  - Qwen3.8-Flash-Next IQR-V4 (113 GiB) does not fit one card's memory; four cards hold every expert.
    One card (`flashnext-1card`, a preview) holds what fits and reads the rest (about 42 GiB) from a
    pinned host pool: it needs about 80 GiB of free host memory.
  - DeepSeek-V4.1-Flash-1017 (a 251 GiB file, the largest) runs on four cards with every routed expert on
    them; its 103 GiB Engram table is read from the file, so keep the file on a fast local drive. On two
    cards the experts that do not fit are held in host memory: about 61 GiB less is available while it
    serves, and it refuses to start when it would leave less than 6 GiB.
  - ERNIE-5.5-Flash-Preview and GLM-5.3-Flash (155 and 159 GiB files) run on four cards only, with the
    experts that do not fit the cards in host memory: about 57-75 GiB less is available while they serve
    on the 128 GB test machine. Each model's host memory, and what fits with less RAM:
    [win/SUPPORT.md, "At a glance"](win/SUPPORT.md#at-a-glance).
  - A process can pin about the shared-memory budget (half of RAM or more), divided by the cards it sees,
    less 2 GiB. Multi-card exchanges go through that pinned memory.
- **Disk** for the models you serve.
- **Recommended:** an integrated GPU or another display card for the desktop. The engine never runs a model
  on an integrated GPU beside a discrete card, but while HIP can still see it, it divides the pinned-memory
  limit and turns HIP virtual memory off. `serve.ps1` hides it from HIP unless told otherwise, and `-Bus`
  chooses the cards that serve ([step 4](#4-start-a-server)).

### 2. Get the package

Download `Brilliance-0.4.0-<sha>-win64.zip` from the
[v0.4.0 release](https://github.com/adamczhang/Brilliance/releases/tag/v0.4.0) (the previous release,
`Brilliance-0.3.4-<sha>-win64.zip`, is on the [v0.3.4 release](https://github.com/adamczhang/Brilliance/releases/tag/v0.3.4)), check it
against the `.sha256` beside it (`Get-FileHash <zip>` in PowerShell), and unzip it anywhere; a path with spaces
works. You can also [build it from source](#building-from-source). With no usable GPU, the same package serves
on the CPU: `serve.ps1 -Cpu` ([Serving on the CPU](#serving-on-the-cpu)). A CPU-only package
(`Brilliance-<version>-<sha>-win64-cpu.zip`), which serves on the CPU kernels and needs no card, can be built
from source; it is not published with this release.

| In the package | What it is |
|---|---|
| `bin\` | `radiance.exe`, the `rad-*` tools, the HIP runtime, FFmpeg, the VC++ runtime; `brl-stacks.exe` for reading a hung server |
| `share\radiance\` | the plugins (kernels, architectures, quantizers) and the conversion recipes |
| `share\doc\radiance\` | `LICENSE`, `NOTICE`, and the third-party licences under `third_party\` |
| `profiles\` | YAML profiles; status and card count for each in [step 4](#4-start-a-server) |
| `libexec\brilliance\` | `hfget.ps1`, the Hugging Face fetcher |
| `tools\` | `serve-bg.ps1`, `stop-server.ps1`, `reload-server.ps1`, `STACKS.md` |
| `serve.ps1` | starts a profile, choosing cards by PCI bus |
| `PREVIEW.md`, `SUPPORT.md`, `SERVICE.md` | quick start and limits, models and known issues, Windows service preview |
| `REFERENCE.md` | every setting: profile keys, script parameters, tool flags and environment variables, with defaults |
| `MANIFEST.json` | the source commit, toolchain, HIP runtime and the driver on the build machine, and the SHA-256 of every other file in the package |

Nothing else is installed: no ROCm, no VC++ redistributable.

**Open PowerShell in the unzipped folder:** in File Explorer, type `powershell` in the folder's address bar
and press Enter. Windows PowerShell runs no scripts on many machines until told to, so allow the package's
scripts for this window only:

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force   # this PowerShell window only; nothing is changed for good
```

Run that again in each new PowerShell window you use for the commands below. If it reports that a policy set
by your organisation overrides it, the scripts cannot run on that machine until its administrator allows
them; check the ZIP's hash and follow your organisation's script policy.

### 3. Get a model

The profiles serve the model containers in the table below. There are two ways in, each on one card:

- **A small first run:** MiniCPM5-2B IQ8R, `minicpm5-2b-1card`, a 3.04 GiB text-only model that loads in
  seconds ([below](#a-small-first-run-minicpm5-2b)). Good on a slow link or a small disk.
- **The full example:** Qwen3.8-27B IQ4R-L-V4, `qwen27-preview`, 17.42 GiB, with tools,
  pictures and video. The numbered steps below and steps 4 to 6 use it.

Every container is on Hugging Face:

| Container file | Repository | Size | Profiles |
|---|---|---|---|
| `minicpm5-2b-iq8r.rad` | [`StillDeadcode/minicpm5-2b-iq8r`](https://huggingface.co/StillDeadcode/minicpm5-2b-iq8r) | 3.04 GiB | `minicpm5-2b-1card` |
| `inkling-2-mini-iq4r-v4.rad` | [`StillDeadcode/inkling-2-mini-iq4r-v4`](https://huggingface.co/StillDeadcode/inkling-2-mini-iq4r-v4) | 14.43 GiB | `inkling2-mini-iqr-v4-1card` |
| `qwen3.8-27b-iq4r-l-v4.rad` | [`StillDeadcode/qwen3.8-27b-iqr-v4`](https://huggingface.co/StillDeadcode/qwen3.8-27b-iqr-v4) | 17.42 GiB | `qwen27-preview`, `qwen27-8k-plain` |
| `qwen3.8-27b-iq8r-v4.rad` | the same repository | 27.58 GiB | `qwen27-iq8r-1card`, `qwen27-iq8r-2card` |
| `qwen3.8-next-flash-iqr-v4.rad` | [`StillDeadcode/qwen3.8-next-flash-iqr-v4`](https://huggingface.co/StillDeadcode/qwen3.8-next-flash-iqr-v4) | 113.32 GiB | `flashnext-4card`, `flashnext-2card`, `flashnext-2card-fast`, `flashnext-2card-512k` |
| `gemma4-31b-a4.rad` | [`keptn/gemma4-31b-a4`](https://huggingface.co/keptn/gemma4-31b-a4) | 19.95 GiB | `gemma4-31b-1card` |
| `gemma4-12b-i8g.rad` | [`keptn/gemma4-12b-i8g`](https://huggingface.co/keptn/gemma4-12b-i8g) | 13.79 GiB | `gemma4-12b-1card` |
| `qwen3.6-35b-a3b-iq8r.rad` | [`StillDeadcode/qwen3.6-35b-a3b-iq8r`](https://huggingface.co/StillDeadcode/qwen3.6-35b-a3b-iq8r) | 35.04 GiB | `qwen36-35b-2card` |
| `qwen4-35b-a3b-iq4r-v4-df2.rad` | [`davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4-DFlash2`](https://huggingface.co/davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4-DFlash2) | 39.85 GiB | `qwen4-35b-1card-df2`, `qwen4-35b-1card-df2-fixed`, `qwen4-35b-1card-df2-nodraft`, `qwen4-35b-1card-df2-ngram-ram` |
| `qwen4-35b-a3b-iq4r-v4.rad` | [`davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4`](https://huggingface.co/davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4) | 39.80 GiB | `qwen4-35b-1card-mtp` |
| `qwen4-35b-a3b-iq8r.rad` | [`davetha/Qwen4-35B-A3B-Radiance-IQ8R`](https://huggingface.co/davetha/Qwen4-35B-A3B-Radiance-IQ8R) | 54.52 GiB | `qwen4-35b-iq8r-2card` |
| `qwen4-35b-a3b-iq8r-df2.rad` | [`StillDeadcode/qwen4-35b-a3b-iq8r-rtn`](https://huggingface.co/StillDeadcode/qwen4-35b-a3b-iq8r-rtn) | 54.20 GiB | `qwen4-35b-iq8r-df2-2card` |
| `qwen4-35b-a3b-iq4r-v4.rad` (rkcth's) | [`rkcth/Qwen4-35B-A3B-Radiance-IQ4R-v4`](https://huggingface.co/rkcth/Qwen4-35B-A3B-Radiance-IQ4R-v4) | 40.50 GiB | `qwen4-35b-iq4r-2card` |
| `muse-glimmer-30b-iq8r-dflash.rad` | [`StillDeadcode/muse-glimmer-30b-iq8r-dflash`](https://huggingface.co/StillDeadcode/muse-glimmer-30b-iq8r-dflash) | 35.66 GiB | `muse-glimmer-30b-2card` |
| `flux-3-klein-iq8r.rad` | [`StillDeadcode/radiance-flux-3-klein-iq8r`](https://huggingface.co/StillDeadcode/radiance-flux-3-klein-iq8r) (gated: accept its licence with your own account) | 9.35 GiB | `flux3-klein-1card` |
| `krea-2-turbo-iq8r.rad` | [`StillDeadcode/krea-2-turbo-radiance-iq8r`](https://huggingface.co/StillDeadcode/krea-2-turbo-radiance-iq8r) (gated: accept its licence with your own account) | 16.37 GiB | `krea2-turbo-1card` |
| `qwen-image-2.1-iq8r.rad` | [`StillDeadcode/radiance-qwen-image-2.1-iq8r`](https://huggingface.co/StillDeadcode/radiance-qwen-image-2.1-iq8r) | 16.13 GiB | `qwen-image-1card` |
| `ltx-2.5-distilled-iq8r.rad` | [`StillDeadcode/radiance-ltx-2.5-distilled-iq8r`](https://huggingface.co/StillDeadcode/radiance-ltx-2.5-distilled-iq8r) (gated: accept its licence with your own account) | 36.86 GiB | `ltx-2.5-1card` |
| `deepseek-v4.1-flash-1017-ud-iq1_s-dspark-q8_0.rad` | [`dad-vibes/DeepSeek-V4.1-Flash-1017-UD-IQ1_S-rad`](https://huggingface.co/dad-vibes/DeepSeek-V4.1-Flash-1017-UD-IQ1_S-rad) (26 parts to join, as its README says; `-Fetch` does not join them; bakon3's uncensored `deepseek-v4.1-flash-1017-uncensored.rad`, which has the same trunk, also serves) | 257.85 GiB | `deepseek41-4card`, `deepseek41-2card`, `deepseek41-2card-oneproc` |
| `hy4-flash-iqr-v4-u3.rad` | [`keptn/hy4-flash-iqr-v4`](https://huggingface.co/keptn/hy4-flash-iqr-v4) | 128.61 GiB | `hy4-4card-dfly`, `hy4-2card`, `hy4-2card-dfly` |
| `ernie55-iq8r-dspark.rad` (with `ernie55-chat-template.jinja`, which the profile needs) | [`gostar77/ernie-5.5-flash-iq8r-dspark-radiance`](https://huggingface.co/gostar77/ernie-5.5-flash-iq8r-dspark-radiance) | 154.62 GiB | `ernie55-4card` |
| `glm53-flash-iqr-v4.rad` | [`animusnull/glm-5.3-flash-iqr-v4`](https://huggingface.co/animusnull/glm-5.3-flash-iqr-v4) | 158.94 GiB | `glm53-flash-4card-ppc`, `glm53-flash-4card`, `glm53-flash-4card-ppc-b32`, `glm53-flash-4card-b32` |

Each profile's comment has its file's SHA-256 (`qwen3.8-27b-iq4r-l-v4.rad`:
`d57d1428218e20a4cd578c3e286f30a2e566e589c832bf5004f49e164cb48ae4`). The other models in
[Supported models](#supported-models) have no profile in the package.

**Nemotron 3.5 Rerank 8B is not a container.** `nemotron-rerank-1card` serves NVIDIA's
[`nvidia/Nemotron-3.5-Rerank-8B-BF16`](https://huggingface.co/nvidia/Nemotron-3.5-Rerank-8B-BF16)
safetensors folder as it ships (16.78 GB, not gated); no `.rad` is needed.
`.\serve.ps1 nemotron-rerank-1card -Fetch -Bus 3` fetches the whole folder and serves it
([Fetching with serve.ps1](#fetching-with-serveps1)); `-Model <the folder>` serves a copy you already
have. [PREVIEW.md](win/PREVIEW.md), "Reranking (Nemotron 3.5 Rerank 8B)", has requests, the response
and the limits.

1. **Choose where the file goes.** Every profile expects `D:\models\hf\<owner>\<repo>\<file>`. Put it there
   and the profile needs no edit; any other folder works once you edit the profile (step 3 below).
2. **Download the one file**, from the repository's "Files" page or with the package's fetcher. The fetcher
   resumes a partial download and checks each large file it downloads against the SHA-256 the repository
   lists (`HF_TOKEN` authenticates a gated or private repository):

   ```powershell
   # .\libexec\brilliance\hfget.ps1 <repo-id> <dest-dir> <revision> <file>
   .\libexec\brilliance\hfget.ps1 StillDeadcode/qwen3.8-27b-iqr-v4 D:\models\hf\StillDeadcode\qwen3.8-27b-iqr-v4 main qwen3.8-27b-iq4r-l-v4.rad
   Get-FileHash D:\models\hf\StillDeadcode\qwen3.8-27b-iqr-v4\qwen3.8-27b-iq4r-l-v4.rad   # compare with the SHA-256 above
   ```

3. **Elsewhere, point the profile at it:** open `profiles\qwen27-preview.yaml` in a text editor and change the
   `model:` line to the file's full path. Use forward slashes, and put a path with spaces in double quotes:

   ```yaml
   models:
     qwen3.8-27b:
       model: "C:/Users/me/My Models/qwen3.8-27b-iq4r-l-v4.rad"
   ```

   `qwen3.8-27b`, the name above `model:`, is the model's name in the API.
4. **Check the path:** `Test-Path` on it must print `True`. The profile check in step 4 reads the YAML only and
   does not open the model file.

**A model is served from where its `model:` points.** `serve.ps1` copies nothing; keep the files on the
fastest drive you have.

#### Fetching with serve.ps1

Steps 1 to 4 can be one command. `-Fetch` fetches the file a profile names in its
`# brilliance-fetch: <owner/repo> <revision> <file>` line, then serves it, with no edit to the profile.
A line that names no file fetches the whole repository and serves the folder, as
`nemotron-rerank-1card` does (above):

```powershell
.\serve.ps1 qwen27-preview -Fetch -Bus 3
.\serve.ps1 qwen27-preview -Fetch -Bus 3 -WhatIf   # the plan only: nothing is fetched or started
```

- Before a byte moves it prints the repository, the revision and the commit it resolves to, the destination
  and each file's size in bytes.
- The destination is `<dir>\<owner>\<repo>`. `<dir>` is `-ModelDir` if given, else `BRILLIANCE_HF_CACHE`,
  else `%LOCALAPPDATA%\radiance\hf`: the same store as a repository named as `model:` (below).
- A whole copy is kept with no transfer. A cut transfer is tried again from where it stopped, up to six
  times, and resumes when the command runs again. Each file is checked against its SHA-256 before it is
  kept, and the verified file is what the server is given.
- With no network, a copy a complete fetch left is served, and the output says so.
- The profile's `model:` line is not read and the file is not changed. `-Model <path>` does the same for a
  file you fetched yourself. In a profile of several models, `-ModelName` says which one.

`hfget.ps1` alone prints the same plan, and `-Plan` stops after it. Without a file it refuses a repository of
several containers, listing each with its size, before anything is downloaded.

**Or name a repository** as `model: owner/name`. When the model loads, the server fetches the whole
repository with `hfget.ps1` into `<dir>\<owner>\<name>`. `<dir>` is `download-dir:` under `server:` if set,
else `BRILLIANCE_HF_CACHE`, else `XDG_CACHE_HOME\radiance\hf`, else `%LOCALAPPDATA%\radiance\hf`.

- It serves the repository's one top-level `.rad`; with none, a directory of supported checkpoint files.
- A repository with several containers, such as `qwen3.8-27b-iqr-v4`, is refused before anything is
  downloaded, naming each with its size. Fetch the one file instead, as above.
- At each load it checks the repository for changes. If the check changes nothing on disk (the repository
  cannot be listed, say) and a complete copy was fetched before, that copy is served; any other failed
  transfer stops the load.
- Without `model-revision:` it follows the repository's `main` branch. Name a tag or a commit so a restart
  does not bring weights nobody reviewed.

#### A small first run: MiniCPM5-2B

MiniCPM5-2B IQ8R answers text only, loads in about 4 s and holds about 9 GiB of the card. Its profile has
thinking off, so the answer arrives in `content` at once. The alpha.5 RC4 package qualified this first
run on one card with a local model file on 2026-11-22. Fetching the model was outside that run.
[RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification)

Use the PowerShell window from [step 2](#2-get-the-package).

1. **Fetch it and start it** on the card's PCI bus ([step 4](#4-start-a-server) shows how to find it):

   ```powershell
   .\serve.ps1 minicpm5-2b-1card -Fetch -Bus 3
   ```

   `-Fetch` gets `minicpm5-2b-iq8r.rad` (3.04 GiB, 3,267,162,112 bytes, SHA-256
   `6048448b1ffbb29df9ed44d5277cc00fc71db686959cc67f678c203e4d1d80ac`) from
   [`StillDeadcode/minicpm5-2b-iq8r`](https://huggingface.co/StillDeadcode/minicpm5-2b-iq8r), as
   [Fetching with serve.ps1](#fetching-with-serveps1) describes, then serves it. No edit to the profile. Without
   a card, use `-Cpu` in place of `-Bus 3` ([Serving on the CPU](#serving-on-the-cpu)). It is ready when it
   prints `server: listening on http://127.0.0.1:8000`.
2. **Use a local copy** by replacing `-Fetch` with `-Model <its path>`. Rerun with `-Fetch` to check the Hub
   and reuse the file if it still matches.
3. **Ask it something**, from a second PowerShell window:

   ```powershell
   $body = '{"model":"minicpm5-2b","messages":[{"role":"user","content":"What is the capital of France? One sentence."}],"max_tokens":64,"temperature":0}'
   Invoke-RestMethod -Method Post -Uri http://127.0.0.1:8000/v1/chat/completions -ContentType application/json -Body $body |
     ForEach-Object { $_.choices[0].message.content }
   ```

   Or **in cmd** (not PowerShell, which strips the `\"` quotes and gets a 400), with the `curl.exe` Windows
   ships:

   ```
   curl.exe http://127.0.0.1:8000/v1/chat/completions -H "Content-Type: application/json" -d "{\"model\":\"minicpm5-2b\",\"messages\":[{\"role\":\"user\",\"content\":\"What is the capital of France? One sentence.\"}],\"max_tokens\":64,\"temperature\":0}"
   ```

   The reply in `choices[0].message.content` should name Paris.

4. **Stop it** with Ctrl-C in its window ([step 6](#6-stop-it)).

To let it reason first, a request sends `"chat_template_kwargs": {"enable_thinking": true}`. For
picture and video input, use `qwen27-preview`.

### 4. Start a server

In the PowerShell window from [step 2](#2-get-the-package), in the unzipped folder.

**Find the card's PCI bus number.** In Device Manager, expand "Display adapters", double-click the Radeon
AI PRO R9700 and read "Location" on the General tab: `PCI bus 3, device 0, function 0` is bus 3. Or list
every display adapter at once:

```powershell
Get-PnpDevice -Class Display -PresentOnly | ForEach-Object { '{0}: {1}' -f $_.FriendlyName, (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_LocationInfo).Data }
```

`-Bus` takes these decimal numbers. Some tools, and the server's own log, write the bus in hexadecimal
(`0000:20:00.0` is bus 32); `-Bus` takes that form too, or `0x20`. Put your bus number where the commands
below say `3`. A machine with one discrete card can leave `-Bus` out.

**Check the profile, then start the server in this window:**

```powershell
.\serve.ps1 qwen27-preview -Check     # on success, prints "model qwen3.8-27b = <path>, tp 1" and exits 0
.\serve.ps1 qwen27-preview -Bus 3     # serve on the card at PCI bus 3
```

- Lines starting `I ` are the server's log, written to standard error; they are not errors. `W ` is a
  warning, `E ` an error.
- It is ready when it prints `server: listening on http://127.0.0.1:8000`, once the model has loaded. Leave
  this window open and send requests from a second PowerShell window ([step 5](#5-send-a-first-request)).
- **`-Bus`** picks cards by PCI bus number, one or several (`-Bus 3,9`). `-Device` takes HIP indices
  instead. With neither, the server sees the cards `$env:HIP_VISIBLE_DEVICES` names if this window set it,
  and otherwise every discrete card, with an integrated GPU hidden from HIP: the engine runs no model on
  one beside a discrete card, and one left visible would divide the pinned-memory limit and turn HIP
  virtual memory off. A machine with one discrete card needs no `-Bus`, integrated GPU or not.
- **The launcher lists the selected PCI buses and the HIP visibility mask.** Windows HIP determines
  the visible device order regardless of the order passed to `-Bus` or `-Device`. A profile's
  `cards:` and `memory.card-headroom-mib` use the server's device ordinals. The engine's startup
  report shows each serving rank's PCI address, HIP ordinal and device name. With `-Background`,
  find those lines in the launch log.
- **The dashboard** is at `http://127.0.0.1:8000/`: models, memory, performance, requests and sessions.
- **The terms of use** are at `http://127.0.0.1:8000/terms`, linked from the dashboard
  ([step 7](#7-serve-the-local-network)), and the models' full licence texts at `/terms/licenses`.
- **`-WhatIf`** prints what a start would set (the cards, the environment) and the command line, and the
  host, port and key the server reads from the profile with them; it starts nothing.
- **The environment:** a profile can set runtime variables in comment lines, `# brilliance-env: NAME=VALUE`,
  and `-Env NAME=VALUE[,NAME=VALUE]` adds or overrides them for one start. Only names starting `GPU_`,
  `HIP_`, `AMD_`, `BRILLIANCE_` and `RADIANCE_` are taken. `HIP_VISIBLE_DEVICES` is refused (choose cards
  with `-Bus` or `-Device`), and so is any name containing `KEY`, `TOKEN`, `SECRET` or `PASSWORD`. They are
  set for the server only, and the startup output names each one.
- **Every setting** (each profile key, `serve.ps1` parameter and environment variable, with its default
  and who should change it) is listed in [REFERENCE.md](REFERENCE.md).
- `bin\radiance.exe --config profiles\qwen27-preview.yaml` works too. With an integrated GPU or several cards,
  set `$env:HIP_VISIBLE_DEVICES` to the card's HIP index first. It does not read `# brilliance-env:` lines:
  set those variables yourself.

**Or start it in the background**, with no window of its own, and keep using this one:

```powershell
$server = .\serve.ps1 qwen27-preview -Bus 3 -Background                  # the server's process ID
Select-String -Path .\radiance-qwen27-preview.log -Pattern 'listening on'   # prints the line once it is ready
```

- The log goes to `radiance-<profile>.log` in the current folder. `-Log` names another: a file name
  (`-Log srv.log`, in the current folder) or a full path (`-Log "$env:USERPROFILE\qwen27.log"`). It starts
  with `serve.ps1`'s own lines (the cards, any `-Listen`, `-Port` or `-ApiKey`, and the file a reload
  rereads), then the server's.
- `Get-Content .\radiance-qwen27-preview.log -Tail 20` shows the end of the log; a start that fails says why
  there.
- Stop it with `tools\stop-server.ps1` ([step 6](#6-stop-it)), never from Task Manager.

| Profile | Model | Cards | Status | Context | Requests at once | Speculation | KV cache |
|---|---|---|---|---|---|---|---|
| `minicpm5-2b-1card` | MiniCPM5-2B IQ8R (text) | 1 | **Qualified** for the local first run and tested text and tool APIs. Active decode cancellation is unverified. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) | 32K | 4 | DSpark, depth 7 | bf16 |
| `qwen27-preview` | Qwen3.8-27B IQ4R-L-V4 | 1 | **Qualified** | 32K | 4 | DFlash2, depth 7 | bf16 |
| `qwen27-8k-plain` | Qwen3.8-27B IQ4R-L-V4 | 1 | **Qualified** | 8K | 1 | off | bf16 |
| `qwen27-iq8r-1card` | Qwen3.8-27B IQ8R-V4 | 1 | **Soak-clean** | 16K (about 55.6K tokens of KV cache in all) | 4 | DFlash2 | int8 |
| `qwen27-iq8r-2card` | Qwen3.8-27B IQ8R-V4 | 2 (TP2) | **Soak-clean** | 32K | 4 | DFlash2 | bf16 |
| `flashnext-4card` | Qwen3.8-Flash-Next IQR-V4 | 4 (TP4), every expert on the cards | **Supported**. Long-run stability is unproven on the current profile; its stops are bounded without CPU load beside them, and a stop beside a large build is untested. [Known issues](win/SUPPORT.md#known-issues) | 256K | 8 | MTP, adaptive depth to 5 | bf16 |
| `flashnext-4card-b32` | Qwen3.8-Flash-Next IQR-V4 | 4 (TP4), every expert on the cards | **Supported**, as `flashnext-4card`: the fourth card in the startup report keeps about 1 GiB more free, and every card's KV cache is about 1 GiB smaller; greedy text identical | 256K | 8 | MTP, adaptive depth to 5 | bf16 |
| `flashnext-2card` | Qwen3.8-Flash-Next IQR-V4 | 2 (TP2), experts tiered to host memory | **Supported**, recommended safe profile | 256K | 8 | MTP, adaptive depth to 5 | int8 |
| `flashnext-2card-fast` | Qwen3.8-Flash-Next IQR-V4 | 2 (TP2), experts tiered to host memory | **Runs** (functional smoke), fastest option | 256K | 8 | MTP, adaptive depth to 5 | int8 |
| `flashnext-2card-512k` | Qwen3.8-Flash-Next IQR-V4, static YaRN | 2 (TP2), experts tiered to host memory | **Runs**: loads and retrieves at 500K and 520K ([SUPPORT.md](win/SUPPORT.md#context-slots-and-the-kv-cache)) | 512K | 2 | MTP, adaptive depth to 5 | int8 |
| `flashnext-1card` | Qwen3.8-Flash-Next IQR-V4 | 1, experts tiered to host memory | **Preview**; needs about 80 GiB of free host memory, and does not speed up with more requests at once ([SUPPORT.md](win/SUPPORT.md#known-issues)) | 200K | 4 | MTP, depth 3 | int8 |
| `gemma4-31b-1card` | Gemma 4 31B a4 | 1 | **Qualified** | 32K | 2 | MTP, depth 3 | bf16 |
| `gemma4-12b-1card` | Gemma 4 12B i8g | 1 | **Qualified** | 32K | 4 | MTP, depth 3 | bf16 |
| `inkling2-mini-iqr-v4-1card` | Inkling 2 Mini IQ4R-V4, DFlash2 (text, tools, pictures) | 1 | **Preview**: chat, Responses, Messages, streaming, tools and a picture pass the API checks; not soaked | 128K | 4 | DFlash2, depth 7, adaptive window | int8 |
| `qwen36-35b-2card` | Qwen3.6-35B-A3B IQ8R | 2 (TP2), every expert on the cards | **Qualified** | 32K | 4 | MTP, depth 3 | int8 |
| `qwen4-35b-1card-df2` | Qwen4-35B-A3B IQ4R-V4 + DFlash2 (text, tools) | 1 | **Preview**: loads and serves; greedy consistency checks pass. Greedy text can vary between runs at near-ties (adaptive draft window) | 200K | 4 | DFlash2, depth 7, adaptive window | int8 |
| `qwen4-35b-1card-df2-fixed` | Qwen4-35B-A3B IQ4R-V4 + DFlash2 (text, tools) | 1 | **Preview**: as `qwen4-35b-1card-df2`, a fixed draft window; greedy text repeats exactly | 200K | 4 | DFlash2, depth 7, fixed | int8 |
| `qwen4-35b-1card-df2-nodraft` | Qwen4-35B-A3B IQ4R-V4 + DFlash2 container (text, tools) | 1 | **Preview**: the drafter off | 200K | 4 | off | int8 |
| `qwen4-35b-1card-df2-ngram-ram` | Qwen4-35B-A3B IQ4R-V4 + DFlash2 (text, tools) | 1 | **Preview**: the n-gram table pinned in host RAM (about 26 GiB of host memory) | 200K | 4 | DFlash2, depth 7, adaptive window | int8 |
| `qwen4-35b-1card-mtp` | Qwen4-35B-A3B IQ4R-V4 with its MTP head (text, tools) | 1 | **Preview**: loads and serves; greedy consistency checks pass | 200K | 4 | MTP, depth 2, adaptive window | int8 |
| `qwen4-35b-iq8r-2card` | Qwen4-35B-A3B IQ8R (text, tools) | 2 (TP2) | **Preview**: loads and serves; greedy consistency checks pass | 200K | 8 | MTP, depth 3 | int8 |
| `qwen4-35b-iq8r-df2-2card` | Qwen4-35B-A3B IQ8R + DFlash2 (text, tools) | 2 (TP2) | **Preview**: loads and serves; greedy consistency checks pass | 200K | 8 | DFlash2, depth 7, adaptive window | int8 |
| `qwen4-35b-iq4r-2card` | Qwen4-35B-A3B IQ4R-v4, rkcth's (text, tools) | 2 (TP2) | **Preview**: loads and serves; greedy consistency checks pass | 200K | 8 | MTP, depth 3 | int8 |
| `muse-glimmer-30b-2card` | Muse Glimmer 30B IQ8R + DFlash (text, pictures, video in) | 2 (TP2) | **Preview**: loads and serves; new in 0.4.0 | 32K | 4 | DFlash | int8 |
| `qwen-image-1card` | Qwen-Image 2.1 IQ8R (pictures) | 1 | **Qualified** for generation; edits: known issue 13 | Pictures to 2048x2048, the default | - | off | - |
| `flux3-klein-1card` | FLUX.3 [klein] IQ8R (pictures, edits) | 1 | **Preview** for generation and edits; new in 0.4.0; non-commercial licence | Pictures to 2048x2048, 1024x1024 by default | - | off | - |
| `krea2-turbo-1card` | Krea 2 Turbo IQ8R (pictures) | 1 | **Preview** for generation; new in 0.4.0; Krea 2 Community License | Pictures to 2048x2048, 1024x1024 by default | - | off | - |
| `ltx-2.5-1card` | LTX-2.5 distilled IQ8R (video with sound) | 1 | **Qualified** for standalone jobs with `h264_mf`. AMD AMF encoding is not yet qualified. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) | Videos to 6.7 s, 960x544 by default | 1 | off | - |
| `embeddinggemma2-1card` | EmbeddingGemma 2 bf16 (`/v1/embeddings`) | 1 | **Qualified** | 8,192 tokens an input | 64 | off | - |
| `qwen3-asr-1card` | Qwen3-ASR 1.7B bf16 (`/v1/audio/transcriptions`, `/v1/realtime`) | 1 | **Qualified** | - | 16 | off | - |
| `nemotron-rerank-1card` | Nemotron 3.5 Rerank 8B BF16 (`/rerank`, `/v1/rerank`) | 1 | **Qualified** | 32,768 tokens a pair | - | off | - |
| `sdxl-1card` | SDXL base 1.0 bf16 (pictures) | 1 | **Qualified** for `/v1/images/generations` | - | - | off | - |
| `deepseek41-4card` | DeepSeek-V4.1-Flash-1017 (the stock UD-IQ1_S container; text) | 4 (TP4), every routed expert on the cards | **Runs, not yet qualified** (preview) | 4K | 1 | off | bf16 |
| `deepseek41-2card` | DeepSeek-V4.1-Flash-1017 (the stock UD-IQ1_S container; text) | 2 (TP2), one process a card ([process-per-card](win/SUPPORT.md#one-process-a-card-process-per-card)), every off-card expert pinned | **Runs, not yet qualified** (preview); about 27.3 tokens/s decode and 1,330-1,510 tokens/s prefill; needs about 80 GiB of host memory available to start; matches four cards in distribution within a measured numeric tolerance ([known issue 14](win/SUPPORT.md#known-issues)); not bit-identical to `deepseek41-2card-oneproc` on prompts longer than one prefill pass | 4K | 1 | off | bf16 |
| `deepseek41-2card-oneproc` | DeepSeek-V4.1-Flash-1017 (the stock UD-IQ1_S container; text) | 2 (TP2), one process, experts that do not fit held in host memory | **Runs, not yet qualified** (preview); for machines that cannot admit `deepseek41-2card`; about 23.8 tokens/s decode and 143-148 tokens/s prefill; matches four cards in distribution within a measured numeric tolerance ([known issue 14](win/SUPPORT.md#known-issues)) | 4K | 1 | off | bf16 |
| `hy4-4card-dfly` | Hy4-flash IQR-V4 u3 (text, tools) | 4 (TP4), every routed expert on the cards | **Preview**: loads and serves; smoke and greedy consistency checks pass; pipelined prefill on by default since 0.3.3 (about a third faster prefill from 16K tokens) | 64K | 8 | DFly2, five positions, adaptive depth | bf16 |
| `hy4-2card` | Hy4-flash IQR-V4 u3 (text, tools) | 2 (TP2), experts tiered to host memory | **Preview**: loads and serves; smoke and greedy consistency checks pass | 8K | 1 | off | bf16 |
| `hy4-2card-dfly` | Hy4-flash IQR-V4 u3 (text, tools) | 2 (TP2), experts tiered to host memory | **Preview**: loads and serves; smoke and greedy consistency checks pass; slower on prose than `hy4-2card` | 32K | 2 | DFly2, five positions, adaptive depth | bf16 |
| `hy4-4card-dfly-u4` | Hy4-flash IQR-V4 u4 (text, tools) | 4 (TP4), every expert on the cards | **Preview**: loads and serves; smoke and API checks pass; pipelined prefill on by default since 0.3.3 (about a third faster prefill from 16K tokens) | 64K | 8 | DFly2, five positions, adaptive depth | bf16 |
| `hy4-4card-dfly-u4-b32` | Hy4-flash IQR-V4 u4 (text, tools) | 4 (TP4), every expert on the cards | **Preview**, as `hy4-4card-dfly-u4`: the fourth card keeps about 1 GiB more free, and every card's KV cache is about 1 GiB smaller; greedy text identical | 64K | 8 | DFly2, five positions, adaptive depth | bf16 |
| `hy4-2card-u4` | Hy4-flash IQR-V4 u4 (text, tools) | 2 (TP2), experts tiered to host memory | **Preview**: loads and serves; smoke, API and greedy consistency checks pass; slower than `hy4-2card` (28.7 against 47.3 tokens/s combined decode, one sequence) | 8K | 1 | off | bf16 |
| `ernie55-4card` | ERNIE-5.5-Flash-Preview IQ8R trunk (text, tools) | 4 (TP4), experts tiered to host memory (a pinned pool and ordinary RAM; none read from the file) | **Preview**: loads and serves; smoke, API and greedy consistency checks pass; about 18.5 tokens/s decode on 0.3.4 (decode-hot experts on the cards), about 750-760 tokens/s prefill (pooled experts staged for prefill) | 16K | 1 | off (the bundled DSpark drafter gave identical text and slower decode) | bf16 |
| `ernie55-4card-ppc` | ERNIE-5.5-Flash-Preview IQ8R trunk (text, tools) | 4 (TP4), one process a card ([process-per-card](win/SUPPORT.md#one-process-a-card-process-per-card)), every off-card expert pinned | **Preview**: greedy text bit-identical to one process; soak, stop and rank-fault checks pass; about 26.8 tokens/s decode and about 1,030-1,050 tokens/s prefill on 0.3.4 (one process: about 18.5 and 753-761) | 16K | 1 | off | bf16 |
| `ernie55-4card-b32` | ERNIE-5.5-Flash-Preview IQ8R trunk (text, tools) | 4 (TP4), experts tiered to host memory | **Preview**, as `ernie55-4card`: the fourth card keeps about 1 GiB more free and holds about 1 GiB fewer experts; greedy text identical | 16K | 1 | off | bf16 |
| `ernie55-4card-ppc-b32` | ERNIE-5.5-Flash-Preview IQ8R trunk (text, tools) | 4 (TP4), one process a card, every off-card expert pinned | **Preview**, as `ernie55-4card-ppc`: every card keeps about 1 GiB more free, about 1 GiB of experts a card moved to the pinned pool; greedy text identical | 16K | 1 | off | bf16 |
| `glm53-flash-4card` | GLM-5.3-Flash IQR-V4 (text, tools, pictures) | 4 (TP4), experts tiered to host memory (a pinned pool and ordinary RAM; none read from the file) | **Preview**: loads and serves; smoke, API, picture and greedy consistency checks pass; about 10.5 tokens/s decode (decode-hot experts on the cards) | 64K | 1 | off (the container has no MTP layer) | int8 |
| `glm53-flash-4card-ppc` | GLM-5.3-Flash IQR-V4 (text, tools) | 4 (TP4), one process a card ([process-per-card](win/SUPPORT.md#one-process-a-card-process-per-card)), every off-card expert pinned | **Preview**: smoke, API and greedy consistency checks pass; pictures refused (400); about 18 tokens/s decode, 900 tokens/s prefill | 64K | 1 | off (the container has no MTP layer) | int8 |
| `glm53-flash-4card-b32` | GLM-5.3-Flash IQR-V4 (text, tools, pictures) | 4 (TP4), experts tiered to host memory | **Preview**, as `glm53-flash-4card`: the fourth card keeps about 1 GiB more free and holds about 1 GiB fewer experts; loads and serves, greedy text repeats exactly | 64K | 1 | off | int8 |
| `glm53-flash-4card-ppc-b32` | GLM-5.3-Flash IQR-V4 (text, tools) | 4 (TP4), one process a card, every off-card expert pinned | **Preview**, as `glm53-flash-4card-ppc`: every card keeps about 1 GiB more free, about 1 GiB of experts a card moved to the pinned pool; greedy text identical | 64K | 1 | off | int8 |

- **Context and requests at once are limits, not a promise that all of them fit at full length.** Context is
  the longest one request may be; requests at once is how many the scheduler runs together. All of them
  share one KV cache, which can hold fewer tokens than the two multiplied. On the test machine: about 131K
  tokens for `qwen27-preview` and `minicpm5-2b-1card` (4 x 32K fit), about 55.6K for `qwen27-iq8r-1card`, about 262K for
  `flashnext-2card`, about 524K (one 512K context) for `flashnext-2card-512k` and about 919K for
  `flashnext-4card`. The startup log gives the figure on your machine
  (`kv cache ... tokens`).
- **Name the cards a profile needs** with `-Bus` (or `-Device`): `-Bus 6` for one card, `-Bus 3,9` for two.
  With neither, the server sees `$env:HIP_VISIBLE_DEVICES`'s cards if it is set, else every discrete card
  (an integrated GPU hidden), and the profile takes the first one, two or four in HIP's order. A card left
  visible but unused still costs: HIP virtual memory is on only with exactly one device visible, and the pin
  limit is divided by every device the process sees. Give `-Bus` for `flashnext-4card` too, unless the
  machine has exactly four discrete cards and no `HIP_VISIBLE_DEVICES` set.
- **`flashnext-4card` output can change when requests share a step.** Rounding can change next-token
  distributions, so sampling over requests sent together is looser than the temperature asked
  ([known issue 8](win/SUPPORT.md#known-issues)). Compare repeats of one request from the same cache state.
- **Safe `flashnext-2card`** is the recommended two-card profile. It uses the exact wire with copy
  engines (SDMA) off by default. The server re-sends a lost host-memory write at about 4% of
  single-stream decode. [Known issue 1](win/SUPPORT.md#known-issues)
- **Fastest `flashnext-2card-fast`** uses lossy wht6 and turns SDMA on at launch with
  `.\serve.ps1 flashnext-2card-fast -Bus 3,9`. On two R9700s, wht6 gave about 10% faster
  prefill for 32K–128K prompts. It can change greedy text, with a small measured effect on next-token
  probabilities. SDMA prefill was unchanged and decode gains were inconclusive.
  [Flash-Next profile evidence](win/SUPPORT.md#models-and-card-counts)
- **The Flash-Next profiles are tuned:** the model's full 256K context, prefill steps of up to 6,144
  tokens for a prompt alone in its step (`max-num-batched-tokens: 6144`, `prefill-span: 3`), eight
  linear-state snapshots and the picture and audio encoders in host memory. Each profile's comment explains
  its settings.
- **Leave `p2p:` at `auto`** (the default) in profiles of your own. Windows' driver gives these cards no
  peer-to-peer access, so `auto` exchanges between cards through pinned host memory, and `p2p: on`, which
  some upstream recipes set, refuses to start. The lossy compressed exchange `tp-wire: wht6`
  has the same two-card resend and stop protection. [Known issue 1](win/SUPPORT.md#known-issues)
- `kv-cache-dtype: i8` shrinks the cache: about 5.3 GiB instead of 9.4 GiB for bf16 at 32K x 4 on
  Qwen3.8-27B, about 44% less.

### 5. Send a first request

From a second PowerShell window, once the server prints `server: listening`. These use PowerShell's own
`Invoke-RestMethod` and need no execution-policy change. They are for `qwen27-preview`; for another profile,
use the model name `/v1/models` lists.

```powershell
Invoke-RestMethod http://127.0.0.1:8000/health                 # status ok, the model resident
(Invoke-RestMethod http://127.0.0.1:8000/v1/models).data.id    # the model's name in the API: qwen3.8-27b
$body = @{
  model = 'qwen3.8-27b'
  messages = @(@{ role = 'user'; content = 'Say hello in five words.' })
  enable_thinking = $false
  max_tokens = 64
} | ConvertTo-Json -Depth 10
(Invoke-RestMethod http://127.0.0.1:8000/v1/chat/completions -Method Post -ContentType 'application/json' -Body $body).choices[0].message.content
```

- **Qwen3.8 thinks before it answers** unless a request says otherwise, and its reasoning counts against
  `max_tokens`. With a small limit the whole budget can go on reasoning: the answer comes back empty, with
  `finish_reason` `length`. `enable_thinking = $false` turns thinking off for the request; or give it more
  tokens.
- **Streamed:** `curl.exe`, not `curl`, which in Windows PowerShell is `Invoke-WebRequest` and cannot stream.
  Each `data:` line is one chunk, and the stream ends with `data: [DONE]`:

  ```powershell
  $body = @{ model = 'qwen3.8-27b'; messages = @(@{ role = 'user'; content = 'Count from one to ten.' }); stream = $true; enable_thinking = $false; max_tokens = 100 } | ConvertTo-Json -Depth 10
  $body | curl.exe -sN http://127.0.0.1:8000/v1/chat/completions -H "Content-Type: application/json" --data-binary "@-"
  ```

- **A tool call, round trip:** the model asks for a tool, you run it, and you send the result back with the
  call's `id`. Here the "tool" is a fixed answer:

  ```powershell
  $tools = @(@{ type = 'function'; function = @{
    name = 'get_time'; description = 'The current time in a city'
    parameters = @{ type = 'object'; properties = @{ city = @{ type = 'string' } }; required = @('city') } } })
  $req = @{ model = 'qwen3.8-27b'; tools = $tools; enable_thinking = $false; max_tokens = 300
            messages = @(@{ role = 'user'; content = 'What time is it in Paris? Use get_time.' }) }
  $r = Invoke-RestMethod http://127.0.0.1:8000/v1/chat/completions -Method Post -ContentType 'application/json' -Body ($req | ConvertTo-Json -Depth 10)
  $call = $r.choices[0].message.tool_calls[0]
  $call.function.name; $call.function.arguments                              # get_time {"city":"Paris"}
  $req.messages += $r.choices[0].message                                     # the assistant's tool call
  $req.messages += @{ role = 'tool'; tool_call_id = $call.id; content = '14:05' }   # the tool's result
  (Invoke-RestMethod http://127.0.0.1:8000/v1/chat/completions -Method Post -ContentType 'application/json' -Body ($req | ConvertTo-Json -Depth 10)).choices[0].message.content
  ```

  Streamed, the call arrives in pieces: `delta.tool_calls` chunks carry the `id` and name first, then the
  arguments, and the stream's last chunk says `finish_reason` `tool_calls`.
- **Pictures and video clips** go in Chat Completions as `image_url` and `video_url` content parts (checked on
  Qwen3.8-27B). The Responses and Messages APIs take their own content formats.

#### Connect a client

| Setting | Value |
|---|---|
| OpenAI-style base URL (OpenAI SDKs, Open WebUI, OpenCode and most agents) | `http://127.0.0.1:8000/v1` |
| Anthropic-style base URL (the Anthropic SDK, and clients that add `/v1/messages` themselves) | `http://127.0.0.1:8000` |
| Model | the name `/v1/models` lists: `qwen3.8-27b` for the Qwen3.8-27B profiles |
| API key | none, unless the server was started with one ([step 7](#7-serve-the-local-network)); a client that insists on a key can be given any text, such as `none` |

The routes are `/v1/chat/completions`, `/v1/responses` and `/v1/messages`. A Messages client given the
OpenAI-style base sends to `/v1/v1/messages`, which answers 404.

**OpenCode** was checked with this `opencode.json` in the project folder, against `qwen27-preview` on one
card:

```json
{
  "$schema": "https://opencode.ai/config.json",
  "model": "brilliance/qwen3.8-27b",
  "provider": {
    "brilliance": {
      "npm": "@ai-sdk/openai-compatible",
      "name": "Brilliance",
      "options": { "baseURL": "http://127.0.0.1:8000/v1", "apiKey": "none" },
      "models": {
        "qwen3.8-27b": { "name": "Qwen3.8-27B IQ4R-L-V4", "tool_call": true, "reasoning": true,
                         "limit": { "context": 32768, "output": 4096 } }
      }
    }
  }
}
```

**Open WebUI** connects as an OpenAI API connection with the OpenAI-style base URL above. Other clients and
agents have not been checked; any that lets you set the base URL and model name may work.

### 6. Stop it

- **Ctrl-C** in its window: the server stops taking requests, lets those in flight finish within the drain
  timeout (30 s by default, `drain-timeout:` under `scheduler:`), releases the card and exits.
- **A background server**, or one in another window: `tools\stop-server.ps1` sends Ctrl-Break, the same drain,
  and waits for the exit:

  ```powershell
  .\tools\stop-server.ps1 -ProcessId $server            # "stop: <id> exited in 1.6 s"
  Get-Content .\radiance-qwen27-preview.log -Tail 1     # "radiance exit status 0"
  ```

- **A Flash-Next TP4 stop mid-prefill takes up to the drain time (30 s) and one step.** A request
  still open when the drain runs out gets HTTP 429 and can be sent again. Don't stop a four-card
  server mid-prefill while a large build runs beside it: that case is untested.
  [Known issue 12](win/SUPPORT.md#known-issues)
- **Do not end it from Task Manager** while it is working: a GPU process killed mid-work has taken the driver
  down. A server that does not stop can be read with `bin\brl-stacks.exe` (`tools\STACKS.md`).
- **Reload the YAML** without a restart with `tools\reload-server.ps1 -ProcessId <pid>` (Windows' counterpart
  of `kill -HUP`) or `POST /admin/reload`. The server rereads the file it was started on: for `serve.ps1`,
  the profile itself, so edit it and reload (`reload-server.ps1` prints which file that is). `-Listen`,
  `-Port` and `-ApiKey` stay applied over it. Changed models reload; a change to `server:` or `cards:` is
  refused until a restart.

### 7. Serve the local network

The shipped profiles listen on loopback with no key. To serve the network, set
`host: 0.0.0.0` or a specific network address under `server:`, or use `serve.ps1 -Listen`.

```powershell
$env:MY_KEY = Read-Host 'API key'                                 # set the key in this window first
.\serve.ps1 qwen27-preview -Listen 0.0.0.0 -ApiKey env:MY_KEY   # every IPv4 interface; requires the key MY_KEY holds
.\serve.ps1 qwen27-preview -Listen 0.0.0.0 -ApiKey off          # every IPv4 interface, no key
```

- `-ApiKey` takes `off` or `env:NAME`. A key itself is refused on the command line, where other processes can
  read it. Without `-ApiKey`, the profile's own key setting stands.
- With a key, every inference request must carry it, as `Authorization: Bearer <key>` or `X-Api-Key: <key>`.
  The health probes, the dashboard page and the terms pages stay readable without it; without the key,
  `/health` and `/ping` answer only `{"status": ...}` and its code, not the models or a failure's reason.
  Neither probe loads a model: `/ping?model=NAME` reports the state the model is in, as `/health?model=NAME` does.
- **The key is one secret for every role.** Whoever holds it is the operator, from any address: it opens the
  admin routes too (loading, unloading and holding models, which is the dashboard Sandbox's Start and Stop,
  `/admin/reload`, `/diagnostics`, the fleet view and its history, session and cache resets) and the model's
  file path. There is no inference-only key; give the key only to people you would let run the server.
- **Without a key, everyone who can reach the port** can run inference on every model in the profile (which
  loads a model that is not loaded), read the operational telemetry (`/metrics`, `/stats`, `/sessions`,
  `/server_info`, `/props`, each model's `/history`: request counts and rates, live request ids, cache and
  session sizes, memory figures and model states) and use the dashboard's model pages
  and the Sandbox chat. Only a browser or client on the server's own machine gets the admin routes, the fleet
  view, the file paths and a failed model's load reason. The firewall is then the only thing deciding who that is.
- **The engine defaults to `http://127.0.0.1:8000`.** `.\serve.ps1 <profile> -Check` prints the resolved
  host and its source. It reports `server host 127.0.0.1 (default)` when the profile omits `server.host`
  and no override is applied.
- **A keyless listener beyond loopback logs a warning at startup.** It names the inference,
  model loads, operational telemetry and dashboard access available to anyone who can reach the port.
- **The firewall rule is yours to add.** Allow the port for the private network only (an inbound TCP rule for
  that port, from the local subnet, on the Private profile), never on a public network.
- **Behind a reverse proxy on the same machine**, set a key. Without one, the server tells its own machine from
  the proxy's clients only by the `Host` header the proxy passes on, so the proxy must pass the client's own
  `Host` unchanged: a proxy that rewrites it to the server's address (nginx does by default; add
  `proxy_set_header Host $host;`) makes every remote client the local operator. TLS belongs at that proxy: the
  key is not encrypted on its own. The details are in [docs/GUIDE-BRILLIANCE.md](docs/GUIDE-BRILLIANCE.md#security-the-api-key-guide-66) ("Security").
- **Adopt the terms of use before serving other people.** Some model licences (LTX-2.5's, SDXL's) require
  whoever serves the model to other people to pass its use restrictions on to them as enforceable terms. The
  server shows a terms-of-use page at `/terms`, open without the key. Out of the box it is
  [win/TERMS-OF-USE.md](win/TERMS-OF-USE.md) (`TERMS-OF-USE.md` in the package), a template that carries
  those restrictions. Copy it, make it yours (name yourself, remove the models you do not serve, add your own
  terms), and set `terms-file:` under `server:` in the profile to your copy's full path. A `.html` or `.htm`
  file is served as HTML with scripts blocked, anything else as UTF-8 plain text. The file is read at
  startup, so restart to change it; one that is missing, empty, not UTF-8 or over 1 MiB stops the start. The
  template is not legal advice.

### 8. Optional: run as a Windows service

The LocalSystem service is a **preview in 0.4.0**. Host tests and dry runs cover setup, simulated
stop controls, and a console-mode health, API-key and stop check with no model loaded. Elevated
Service Control Manager (SCM) install, key file permissions (ACL), graceful stop and detachment,
boot and preshutdown, reinstall, and one-restart recovery remain unverified. The launcher's
no-card guard blocks the documented no-GPU recovery drill when HIP enumeration succeeds.

- Unpack into a folder only administrators can change, such as `C:\Program Files\Brilliance`.
  The service runs `radiance.exe` from there as LocalSystem. Use full model paths because the service
  works from its YAML copy under `%ProgramData%\Brilliance`.
- Review `.\serve.ps1 <profile> -Install -WhatIf` without elevation. To try the service, run
  `.\serve.ps1 <profile> -Install` in an elevated PowerShell. `-Manual -NoRestart` lets you
  control every start.
- After starting, check the log, `/health` and a test request. If using `-ApiKey env:NAME`,
  verify the installed key file permissions. A GPU stall can leave the service running without
  triggering recovery.

See the install, uninstall and reinstall steps in [SERVICE.md](win/SERVICE.md).

### Serving on the CPU

Add `-Cpu` to `serve.ps1`, from the GPU package or the CPU package:

```powershell
.\serve.ps1 minicpm5-2b-1card -Cpu
```

`-Cpu` starts the server on the CPU with no GPU at all, and changes nothing in the profile. It applies three
settings over the profile, which the server's startup report names:

- the host backend only: the HIP runtime is never asked for a device, and every card is hidden from it;
- the CPU kernels, `libavx,libref` (the package's `gfx1201` kernels cannot run on the CPU);
- no speculative decoding for any model (the CPU kernels cannot run every drafter; MiniCPM5-2B's cannot).

`-Cpu` takes neither `-Bus` nor `-Device`. A profile of several models keeps only the one-card ones. Without
`-Cpu`, a start that would leave the server no card (HIP shows none, or `HIP_VISIBLE_DEVICES` hides them
all) is refused, so a card that has failed never turns into a CPU server unasked. Expect a fraction of a
card's speed. MiniCPM5-2B IQ8R is **preview** on the CPU kernels with drafting off. Its local
first-run request passed on the alpha.5 RC4 package on 2026-11-22. EmbeddingGemma 2 has separate CPU
embedding coverage. The CPU-only package (`-win64-cpu`) can be built from source.
[RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) · [Known issues 4 and 10](win/SUPPORT.md#known-issues) ·
[Building from source](#building-from-source)

### Getting help

- **Bugs and questions about the Windows build:** open an issue at
  [github.com/adamczhang/Brilliance/issues](https://github.com/adamczhang/Brilliance/issues). Check
  [win/SUPPORT.md](win/SUPPORT.md)'s known issues first.
- **Include:** the release (`0.4.0`, or the `MANIFEST.json` commit), the Adrenalin driver version, the
  cards and the `-Bus` you gave, the profile and anything you changed in it, the exact command (with any key
  removed), and the server's log from its start to the failure.
- **A server that stopped making progress:** read it with `bin\brl-stacks.exe` before stopping it
  (`tools\STACKS.md`), and attach what it prints.
- **Upstream Radiance** ([codeberg.org/StillDeadcode/radiance](https://codeberg.org/StillDeadcode/radiance))
  is for problems that also happen on its Linux build. Report a Windows problem here first.

## Dependencies

### What the package bundles

The [third-party index](win/licenses/THIRD-PARTY.md) lists each DLL, the libraries built into it, its licence
and its source.

| In `bin\` | What it is | Licence |
|---|---|---|
| `amdhip64_7.dll`, `amd_comgr.dll`, `rocm_kpack.dll` | AMD's HIP runtime (HIP 7.17.26434), code-object manager and kernel-pack reader, from AMD's ROCm SDK 10.2.0 wheel | [Component licences and Windows HIP distribution terms](#licence-and-credits) |
| `avcodec-62.dll`, `avformat-62.dll`, `avutil-60.dll`, `swresample-6.dll`, `swscale-9.dll` | FFmpeg 8.1.3, Brilliance's own LGPL shared build (vcpkg, [win/ffmpeg](win/ffmpeg/)): picture, video and audio decoding, picture encoding, and H.264 only through the `h264_amf` and `h264_mf` wrappers over AMD's and Windows' encoders; no H.264 encoder implementation ships ([H.264](#h264)) | LGPL-2.1-or-later, linked dynamically |
| `libomp.dll` | LLVM's OpenMP runtime | Apache-2.0 WITH LLVM-exception AND NCSA |
| `vcruntime140*.dll`, `msvcp140*.dll`, `concrt140.dll`, `vccorlib140.dll` | Microsoft's Visual C++ runtime, app-local | Visual Studio Distributable Code |

The engine's own third-party code (cpp-httplib, yyjson, llama.cpp and the rest) is named in [NOTICE](NOTICE).

### What you need to run it

- **The AMD Adrenalin driver** 32.0.32029.2010 (Adrenalin 26.11.2), the version it was tested on; later
  ones have not been checked.
- **Serving needs no Python.** Python 3 is needed for `rad-export` (`bin\rad-export.cmd`, turning a finetune
  into a container), with torch and safetensors to fold in a LoRA adapter, and for `resolve-stacks.py`,
  which names a hung server's frames (`tools\STACKS.md`). The source tree's test and qualification tools
  (`win\tools\*.py`) use Python too.
- **`rad-export` runs the package's own converter** (`bin\rad-convert.exe`, beside it) and lists its
  recipes (`share\radiance\recipes`). From the unzipped folder:

  ```powershell
  .\bin\rad-export.cmd --list-recipes
  ```

  Export with the finetune's folder and `-o OUTPUT.rad`. `--rad-convert PATH` chooses another converter.
  Its exit status is rad-export's, so a script can tell a failed export.
- `hfget.ps1` uses the `curl.exe` and PowerShell that Windows ships.

### What you need to build from source

- **Git.**
- **Visual Studio Build Tools with the C++ workload:** an MSVC toolset and the Windows SDK
  10.0.26100.0. ROCm's clang compiles against the MSVC STL, the UCRT and the Windows SDK, and links with
  them. `setup.ps1` checks for them and does not install them. MSVC 14.51 is the tested toolset and is
  used whenever it is installed. Without it, `setup.ps1` takes the newest installed 14.x newer than 14.51
  (a fresh Build Tools 18.12 installs 14.52 only) and says so with a warning; add MSVC 14.51 from the
  Visual Studio Installer's Individual components to build with the tested one.
- **Everything else is pinned and fetched by [`win\setup.ps1`](win/setup.ps1)** into `.toolchain\` in the
  checkout, each archive checked against the SHA-256 written in the script:

| `.toolchain\` | Version |
|---|---|
| `rocm-venv` | ROCm 10.2.0 (TheRock wheels: ROCm's clang, the SDK, and the `gfx1201` device libraries) |
| `cmake` | CMake 4.4.5 |
| `ninja` | Ninja 1.13.2 |
| `ffmpeg` | FFmpeg 8.1.3, Brilliance's LGPL shared build ([win/ffmpeg](win/ffmpeg/)), pinned by the zip's SHA-256 |
| `python` | CPython 3.13.18, used only to hold the ROCm wheels |
| `downloads` | the archives themselves, kept so a reinstall needs no network |

The ROCm wheels are installed from `downloads` with `pip --no-index` after their hashes are checked, so a
configure never sees a version the script does not name. The result is recorded in
`.toolchain\toolchain.json`, which `win\env.ps1` reads.

## Supported models

Status words as [win/SUPPORT.md](win/SUPPORT.md) records them, measured on four R9700s at -20% board power
(240 W), -50 mV and the stock VRAM clock (2518 MHz).

**At a glance.** Each model's status and profiles; the memory each one takes, its known limits, its
measured speed and what each status word means are in
[win/SUPPORT.md, "At a glance"](win/SUPPORT.md#at-a-glance), and what is not supported or refused in
[Not supported and refused](win/SUPPORT.md#not-supported-and-refused). "One process a card" is
[process per card](win/SUPPORT.md#one-process-a-card-process-per-card): faster for the big four-card
models, text only.

| Model | Status | Profiles (cards) |
|---|---|---|
| MiniCPM5-2B IQ8R | **Qualified**; **Preview** on the CPU | `minicpm5-2b-1card` (1) |
| Qwen3.8-27B IQ4R-L-V4 | **Qualified** | `qwen27-preview`, `qwen27-8k-plain` (1) |
| Qwen3.8-27B IQ8R-V4 | **Soak-clean** | `qwen27-iq8r-1card` (1), `qwen27-iq8r-2card` (2) |
| Qwen3.8-Flash-Next IQR-V4 | **Supported** on 2 and 4; **Runs**: fast, 512K; **Preview** on 1 | `flashnext-2card` (2, recommended), `flashnext-4card`, `flashnext-4card-b32` (4), `flashnext-2card-fast`, `flashnext-2card-512k` (2), `flashnext-1card` (1) |
| Inkling 2 Mini IQ4R-V4 | **Preview** | `inkling2-mini-iqr-v4-1card` (1) |
| Gemma 4 31B a4, Gemma 4 12B i8g | **Qualified** | `gemma4-31b-1card`, `gemma4-12b-1card` (1) |
| Qwen3.6-35B-A3B IQ8R | **Qualified** | `qwen36-35b-2card` (2) |
| Qwen4-35B-A3B (IQ4R-V4, IQ8R) | **Preview** | `qwen4-35b-1card-df2`, `qwen4-35b-1card-df2-fixed`, `qwen4-35b-1card-df2-nodraft`, `qwen4-35b-1card-df2-ngram-ram`, `qwen4-35b-1card-mtp` (1); `qwen4-35b-iq8r-2card`, `qwen4-35b-iq8r-df2-2card`, `qwen4-35b-iq4r-2card` (2) |
| EmbeddingGemma 2, Qwen3-ASR 1.7B, Nemotron 3.5 Rerank 8B | **Qualified** | `embeddinggemma2-1card`, `qwen3-asr-1card`, `nemotron-rerank-1card` (1) |
| SDXL base 1.0, Qwen-Image 2.1 IQ8R | **Qualified** for generation | `sdxl-1card`, `qwen-image-1card` (1) |
| FLUX.3 [klein] IQ8R, Krea 2 Turbo IQ8R (new in 0.4.0) | **Preview** | `flux3-klein-1card`, `krea2-turbo-1card` (1) |
| Muse Glimmer 30B IQ8R + DFlash (new in 0.4.0) | **Preview** | `muse-glimmer-30b-2card` (2) |
| LTX-2.5 distilled IQ8R | **Qualified** for standalone jobs with `h264_mf` | `ltx-2.5-1card` (1) |
| DeepSeek-V4.1-Flash-1017 (stock UD-IQ1_S) | **Runs, not yet qualified** (preview) | `deepseek41-4card` (4), `deepseek41-2card` (2, one process a card, faster), `deepseek41-2card-oneproc` (2) |
| Hy4-flash IQR-V4 u3 and u4 | **Preview** | `hy4-4card-dfly`, `hy4-4card-dfly-u4`, `hy4-4card-dfly-u4-b32` (4); `hy4-2card`, `hy4-2card-dfly`, `hy4-2card-u4` (2) |
| ERNIE-5.5-Flash-Preview | **Preview**, four cards only | `ernie55-4card-ppc` (4, one process a card, faster), `ernie55-4card` (4), `ernie55-4card-b32`, `ernie55-4card-ppc-b32` (4) |
| GLM-5.3-Flash IQR-V4 | **Preview**, four cards only | `glm53-flash-4card-ppc` (4, one process a card, faster, text), `glm53-flash-4card` (4, also pictures), `glm53-flash-4card-b32`, `glm53-flash-4card-ppc-b32` (4) |
| Swift-1.5-Qwen3.8-Flash-Next (frank8465's `-tier-l`, `-tier-s`) | **Not run**: not yet tested on Windows | none |
| Other upstream models | **Not run** | none |

The details by card count:

| Model (container) | 1 card | 2 cards | 4 cards |
|---|---|---|---|
| Qwen3.8-27B IQ4R-L-V4 ([`StillDeadcode/qwen3.8-27b-iqr-v4`](https://huggingface.co/StillDeadcode/qwen3.8-27b-iqr-v4)) | **Qualified**: 8K and 32K x 4, DFlash2 or plain, bf16 or i8 KV; text, tools, pictures, video | Not run | Not run |
| Qwen3.8-27B IQ8R-V4 (same repository, `qwen3.8-27b-iq8r-v4.rad`, 27.58 GiB) | **Soak-clean**: 16K x 4, int8 KV, DFlash2 | **Soak-clean**: 32K x 4, DFlash2 | Not run |
| Qwen3.8-Flash-Next IQR-V4 ([`StillDeadcode/qwen3.8-next-flash-iqr-v4`](https://huggingface.co/StillDeadcode/qwen3.8-next-flash-iqr-v4), 113 GiB) | **Preview**: upstream's one-card settings, 200K x 4, int8 KV, MTP 3; the experts that do not fit the card (about 42 GiB) in a 43,000 MiB pinned host pool. Chat, Responses, Messages, streaming, tools and a picture pass. About 63 tokens/s combined single-stream decode; it does not speed up with more requests at once (about 56 tokens/s in all at one and at four). It needs about 80 GiB of free host memory. Not soaked. Profile: `flashnext-1card` | **Supported**: with production settings a lost write is re-sent, at about 4% of single-stream decode. Long-run stability is unproven on the current profile. Profile: `flashnext-2card` | **Supported**: every expert on the cards (`placement: all_vram`). Long-run stability is unproven on the current profile; its stops are bounded without CPU load beside them, and a stop beside a large build is untested. Profile: `flashnext-4card` |
| MiniCPM5-2B IQ8R ([`StillDeadcode/minicpm5-2b-iq8r`](https://huggingface.co/StillDeadcode/minicpm5-2b-iq8r), 3.04 GiB) | **Qualified** for the local first run and tested Chat Completions, Responses and Messages text and tool APIs, including streaming. Active decode cancellation is unverified. CPU kernels are **preview** with drafting off (`-Cpu`). Profile: `minicpm5-2b-1card`. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) | - | - |
| Inkling 2 Mini IQ4R-V4 + DFlash2 ([`StillDeadcode/inkling-2-mini-iq4r-v4`](https://huggingface.co/StillDeadcode/inkling-2-mini-iq4r-v4), 14.43 GiB) | **Preview**: the one form radiance 2.3.0 serves Inkling 2 in (IQR-V4 experts, incoai's DFlash2 drafter). Chat, Responses and Anthropic Messages, whole and streamed, tools (typed arguments, several calls, round trips) and a picture pass the API checks on Windows, and malformed requests are refused; not soaked. 128K x 4, int8 KV, DFlash2 seven deep on an adaptive window. The earlier containers (`inkling-2-mini-iq8r.rad`, `inkling2-mini-i8-vl-dspark.rad`) are refused by name since 2.3.0 ([deprecated models](#deprecated-and-unsupported-models)). Profile: `inkling2-mini-iqr-v4-1card` | Not run | - |
| EmbeddingGemma 2 bf16 (`google/embeddinggemma-2`, converted with `rad-convert`, 1.40 GiB) | **Qualified**: `/v1/embeddings` for text, pictures, video and audio; also on the CPU kernels | - | - |
| Qwen3-ASR 1.7B bf16 (`Qwen/Qwen3-ASR-1.7B-hf` as it ships, 4.09 GB) | **Qualified**: `/v1/audio/transcriptions` (5 formats, 4 response forms) and `/v1/realtime`, 16 sequences | - | - |
| Nemotron 3.5 Rerank 8B BF16 (`nvidia/Nemotron-3.5-Rerank-8B-BF16` as it ships, 16.78 GB) | **Qualified**: `/rerank` and `/v1/rerank`, text and picture documents, 32,768 tokens a pair | - | - |
| SDXL base 1.0 bf16 (`stabilityai/stable-diffusion-xl-base-1.0`, the single-file checkpoint converted with `rad-convert`, 6.39 GiB) | **Qualified**: `/v1/images/generations`; PNG, JPEG and WebP; about 5.4 s at 1024x1024, 28 steps | - | - |
| LTX-2.5 distilled IQ8R ([`StillDeadcode/radiance-ltx-2.5-distilled-iq8r`](https://huggingface.co/StillDeadcode/radiance-ltx-2.5-distilled-iq8r), 36.86 GiB; gated, LTX-2.x Community License) | **Qualified** for standalone `/v1/videos` text and image-reference jobs with Windows Media Foundation H.264 (`h264_mf`), including in-progress cancellation. AMD AMF encoding is not yet qualified. Its text encoder is pinned in host memory (about 15.9 GiB pinned in all). Profile: `ltx-2.5-1card`. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) | - | - |
| Gemma 4 31B a4 ([`keptn/gemma4-31b-a4`](https://huggingface.co/keptn/gemma4-31b-a4), 19.95 GiB) | **Qualified**: chat, Responses and Anthropic Messages, whole and streamed; tools; pictures and video; 32K x 2, bf16 KV, MTP. Audio is refused with a 501 | Not run | Not run |
| Gemma 4 12B i8g ([`keptn/gemma4-12b-i8g`](https://huggingface.co/keptn/gemma4-12b-i8g), 13.79 GiB) | **Qualified**: chat, Responses and Anthropic Messages, whole and streamed; tools; pictures, audio and video; 32K x 4, bf16 KV, MTP | - | - |
| Qwen3.6-35B-A3B IQ8R ([`StillDeadcode/qwen3.6-35b-a3b-iq8r`](https://huggingface.co/StillDeadcode/qwen3.6-35b-a3b-iq8r), 35.04 GiB) | - | **Qualified**: chat, Responses and Anthropic Messages, whole and streamed; tools; pictures and video; 32K x 4, int8 KV, MTP; every expert on the cards. It thinks before answering by default. Audio is refused with a 501 | Not run |
| Qwen4-35B-A3B IQ4R-V4 + DFlash2 ([`davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4-DFlash2`](https://huggingface.co/davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4-DFlash2), 39.85 GiB; Apache 2.0, the DFlash2 drafter's card states no licence) | **Preview**: 200K x 4, int8 KV, DFlash2 at depth 7 (adaptive or fixed window, or off), the n-gram table read from the file or pinned in RAM; text and tools; about 28.7 GiB of the card at its peak and about 7 GiB of host memory. Profiles: `qwen4-35b-1card-df2`, `-df2-fixed`, `-df2-nodraft`, `-df2-ngram-ram` | Not run | Not run |
| Qwen4-35B-A3B IQ4R-V4 with MTP ([`davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4`](https://huggingface.co/davetha/Qwen4-35B-A3B-Radiance-IQ4R-V4), 39.80 GiB; Apache 2.0) | **Preview**: as above with the MTP head, depth 2; about 29.4 GiB of the card at its peak. Profile: `qwen4-35b-1card-mtp` | Not run | Not run |
| Qwen4-35B-A3B IQ8R ([`davetha/Qwen4-35B-A3B-Radiance-IQ8R`](https://huggingface.co/davetha/Qwen4-35B-A3B-Radiance-IQ8R), 54.52 GiB; Apache 2.0) | - | **Preview**: 200K x 8, int8 KV, MTP 3; about 29.1 GiB a card. Profile: `qwen4-35b-iq8r-2card` | Not run |
| Qwen4-35B-A3B IQ8R + DFlash2 ([`StillDeadcode/qwen4-35b-a3b-iq8r-rtn`](https://huggingface.co/StillDeadcode/qwen4-35b-a3b-iq8r-rtn), 54.20 GiB; Apache 2.0, the DFlash2 drafter's card states no licence) | - | **Preview**: 200K x 8, int8 KV, DFlash2 adaptive; about 28.3 GiB a card. Profile: `qwen4-35b-iq8r-df2-2card` | Not run |
| Qwen4-35B-A3B IQ4R-v4, rkcth's ([`rkcth/Qwen4-35B-A3B-Radiance-IQ4R-v4`](https://huggingface.co/rkcth/Qwen4-35B-A3B-Radiance-IQ4R-v4), 40.50 GiB; Apache 2.0) | - | **Preview**: 200K x 8, int8 KV, MTP 3; about 21.7 GiB a card. Profile: `qwen4-35b-iq4r-2card` | Not run |
| Qwen-Image 2.1 IQ8R ([`StillDeadcode/radiance-qwen-image-2.1-iq8r`](https://huggingface.co/StillDeadcode/radiance-qwen-image-2.1-iq8r), 16.13 GiB; non-commercial licence) | **Qualified** for generation: `/v1/images/generations`, PNG, JPEG and WebP; a seed repeats its picture byte for byte; sizes from 512x512 to the default 2048x2048. Edits work for most seeds ([known issue 13](win/SUPPORT.md#known-issues)) | Not run | - |
| DeepSeek-V4.1-Flash-1017, the stock UD-IQ1_S container ([`dad-vibes/DeepSeek-V4.1-Flash-1017-UD-IQ1_S-rad`](https://huggingface.co/dad-vibes/DeepSeek-V4.1-Flash-1017-UD-IQ1_S-rad), 257.85 GiB; MIT; the figures were measured with bakon3's uncensored container, which has the same trunk) | - | **Runs, not yet qualified** (preview): experts that do not fit the cards held in host memory. With one process a card (`deepseek41-2card`): every off-card expert in a 32 GiB pinned pool a card, staged to the card for prefill; about 27.3 tokens/s decode and 1,512 / 1,327 tokens/s prefill at 2K / 3.5K; it pins 64 GiB and needs about 80 GiB available to start (Available fell to about 40 GiB while it served). In one process (`deepseek41-2card-oneproc`): a 20 GiB pinned pool a card and about 9 GiB a card in ordinary RAM (about 61-63 GiB less available while it serves); about 23.8 tokens/s decode and 148 / 143 prefill. The two are not bit-identical on prompts longer than one prefill pass. Both match four cards in distribution within a measured numeric tolerance, while greedy text can differ token by token ([known issue 14](win/SUPPORT.md#known-issues)). Send `temperature` with each request. Profiles: `deepseek41-2card`, `deepseek41-2card-oneproc` | **Runs, not yet qualified** (preview): text, chat with thinking on and off; 4K x 1, bf16 KV, no drafting; every routed expert on the cards, the 103 GiB Engram table read from the file. Send `temperature` with each request. Profile: `deepseek41-4card` |
| Hy4-flash IQR-V4 u3 ([`keptn/hy4-flash-iqr-v4`](https://huggingface.co/keptn/hy4-flash-iqr-v4), 128.61 GiB; Tencent Hy License 1.0) | Not run | **Preview**: 8K x 1, no drafting, experts tiered to a pinned host pool; smoke and greedy consistency checks pass. With DFly2 at 32K x 2, slower on prose. Profiles: `hy4-2card`, `hy4-2card-dfly` | **Preview**: 64K x 8, DFly2 drafting, every expert on the cards; smoke and greedy consistency checks pass. Pipelined prefill on by default since 0.3.3: about a third faster prefill from 16K tokens. Profile: `hy4-4card-dfly` |
| Hy4-flash IQR-V4 u4 ([`keptn/hy4-flash-iqr-v4`](https://huggingface.co/keptn/hy4-flash-iqr-v4), `hy4-flash-iqr-v4-u4.rad`, 140.11 GiB; the model card's lowest-KL file; Tencent Hy License 1.0) | Not run | **Preview**: `hy4-2card`'s settings (8K x 1, no drafting) with a 21,504 MiB pinned host pool (u4's experts are about 11.5 GiB larger than u3's); smoke, API and greedy consistency checks pass. 28.7 tokens/s combined decode (one sequence), against 47.3 for u3's `hy4-2card`, the faster profile on two cards. Profile: `hy4-2card-u4` | **Preview**: `hy4-4card-dfly`'s settings (64K x 8, DFly2 drafting, every expert on the cards); smoke and API checks pass. About 157 tokens/s combined decode, the same as u3 on four cards. Pipelined prefill on by default since 0.3.3: about a third faster prefill from 16K tokens. Profile: `hy4-4card-dfly-u4` |
| ERNIE-5.5-Flash-Preview, IQ8R trunk + DSpark ([`gostar77/ernie-5.5-flash-iq8r-dspark-radiance`](https://huggingface.co/gostar77/ernie-5.5-flash-iq8r-dspark-radiance), 154.62 GiB; Apache-2.0) | - | - | **Preview** (TP4): 16K x 1, bf16 KV, drafting off. Each card holds about 19 GiB of experts; the rest sit in an 18 GiB pinned pool and 45 GiB of ordinary RAM, none read from the file. Chat (thinking on and off), raw completions, tools and streaming pass; greedy text repeats exactly. The decode-hot experts stay on the cards (`expert-profile`, shipped beside the profile). About 18.5 tokens/s decode and 750-760 tokens/s prefill at 2K and 8K on 0.3.4, the pooled experts staged for prefill (indications). Needs about 80 GiB of free host memory. Profile: `ernie55-4card`. One process a card ([process-per-card](win/SUPPORT.md#one-process-a-card-process-per-card)): `ernie55-4card-ppc` (every off-card expert pinned and staged for prefill; about 26.8 tokens/s decode, prefill about 1.4 times one process's) |
| GLM-5.3-Flash IQR-V4 ([`animusnull/glm-5.3-flash-iqr-v4`](https://huggingface.co/animusnull/glm-5.3-flash-iqr-v4), 158.94 GiB; MIT) | - | - | **Preview** (TP4): 64K x 1, int8 latent cache, no drafting. With one process a card (`glm53-flash-4card-ppc`, text and tools): every off-card expert in a 48 GiB pinned pool, the decode-hot experts on the cards; about 18 tokens/s decode and 910-920 tokens/s prefill at 2K-8K (indications). In one process (`glm53-flash-4card`, also pictures): each card holds about 23.2 GiB of experts and the rest sit in an 18 GiB pinned pool and 33 GiB of ordinary RAM (the container card's 64 GiB pool is for Linux: Windows lets one four-card process pin about 22.9 GiB); about 10.5 tokens/s decode and 525 tokens/s prefill. Chat (thinking at each effort; `reasoning_effort: low` is the nearest to off), raw completions, tools and streaming pass on both; greedy text repeats exactly. The two profiles' greedy text differs: they split the experts differently ([win/SUPPORT.md](win/SUPPORT.md)). Needs about 95 GiB of free host memory (one process) or 70 GiB (one process a card) |
| Other upstream models | Not run on Windows. The package carries many of upstream's architecture plugins, but no other model has been checked. Speech-synthesis and music models cannot be served by this build | | |

**The profiles** cover qualified, soak-clean, supported and preview configurations.
[Step 4](#4-start-a-server) has their settings.

- MiniCPM5-2B IQ8R, 1 card, **Qualified** for the local first run and tested text and tool APIs with
  `minicpm5-2b-1card` (32K x 4). Active decode cancellation is unverified. CPU kernels are **preview**
  with drafting off. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification)
- Qwen3.8-27B IQ4R-L-V4, 1 card, **Qualified**: `qwen27-preview` (32K x 4) and `qwen27-8k-plain` (8K, one request).
- Qwen3.8-27B IQ8R-V4, 1 card, **Soak-clean**: `qwen27-iq8r-1card`.
- Qwen3.8-27B IQ8R-V4, 2 cards, **Soak-clean**: `qwen27-iq8r-2card`.
- Qwen3.8-Flash-Next IQR-V4, 4 cards, **Supported**: `flashnext-4card`. Long-run stability is
  unproven on the current profile; its stops are bounded without CPU load beside them, and a stop
  beside a large build is untested.
- Qwen3.8-Flash-Next IQR-V4, 2 cards, **Supported**: `flashnext-2card`, upstream's two-card settings, tuned,
  on the exact wire. A lost write is re-sent. Long-run stability is unproven on the current
  profile. A faster prefill for long prompts is opt-in (`-Env BRILLIANCE_TP2_PIPELINE=1`), exact
  on the exact wire.
- Qwen3.8-Flash-Next IQR-V4, 1 card, **Preview**: `flashnext-1card` (200K x 4, MTP 3), the experts that do
  not fit the card in a 43,000 MiB pinned host pool. About 63 tokens/s combined decode, the same in all
  with one request or four; it needs about 80 GiB of free host memory. Not soaked.
- Qwen3.8-Flash-Next IQR-V4, 2 cards, 512K context, **Runs**: `flashnext-2card-512k` (512K x 2, static
  YaRN), not yet qualified. [Context, slots and the KV cache](win/SUPPORT.md#context-slots-and-the-kv-cache)
- Gemma 4 31B a4, 1 card, **Qualified**: `gemma4-31b-1card` (32K x 2).
- Gemma 4 12B i8g, 1 card, **Qualified**: `gemma4-12b-1card` (32K x 4).
- Inkling 2 Mini, 1 card, **Preview**: `inkling2-mini-iqr-v4-1card` (StillDeadcode's IQ4R-V4
  container, 128K x 4, DFlash2 drafting); text, tools and pictures. Chat, Responses, Messages,
  streaming, tools and a picture pass the API checks on Windows; not soaked.
- Qwen3.6-35B-A3B IQ8R, 2 cards, **Qualified**: `qwen36-35b-2card` (32K x 4). It thinks
  before answering by default, and a client's token limit counts the reasoning too.
- Qwen4-35B-A3B, 1 card, **Preview**: `qwen4-35b-1card-df2` (davetha's IQ4R-V4 container with
  RadixArk's DFlash2 drafter, 200K x 4, int8 KV), with `-df2-fixed` (a fixed draft window, so greedy
  text repeats exactly), `-df2-nodraft` and `-df2-ngram-ram` (the n-gram table pinned in host RAM);
  `qwen4-35b-1card-mtp` (the same base weights with the model's MTP head). About 7 GiB of host
  memory with the n-gram table read from the file. 2 cards, **Preview**: `qwen4-35b-iq8r-2card`,
  `qwen4-35b-iq8r-df2-2card` and `qwen4-35b-iq4r-2card` (200K x 8). Text and tools; not soaked.
  Its decode and prefill paths can pick a different token where two nearly tie, as upstream
  documents for this model ([known issues](win/SUPPORT.md#known-issues)).
- Qwen-Image 2.1 IQ8R, 1 card, **Qualified** for generation: `qwen-image-1card`. Some of its edits
  come out with colour noise ([known issue 13](win/SUPPORT.md#known-issues)), and its licence allows
  research and evaluation only ([Licence and credits](#licence-and-credits)).
- LTX-2.5 distilled IQ8R, 1 card, **Qualified** for standalone video jobs from text or a first frame
  with `ltx-2.5-1card` and `h264_mf`. AMD AMF encoding is not yet qualified. Its text encoder and
  token embedding are pinned in host memory (about 15.9 GiB), and its licence carries use restrictions
  you must pass on. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) · [Licence and credits](#licence-and-credits)
- DeepSeek-V4.1-Flash-1017, 4 cards, **Runs, not yet qualified** (preview): `deepseek41-4card` (4K, one
  request), every routed expert on the cards. The engine logs the rank assignments at startup.
- DeepSeek-V4.1-Flash-1017, 2 cards, **Runs, not yet qualified** (preview): `deepseek41-2card`, one process a
  card ([process-per-card](win/SUPPORT.md#one-process-a-card-process-per-card)), every off-card expert pinned
  and staged to the cards for prefill: about 27.3 tokens/s decode and 1,330-1,510 tokens/s prefill. It needs
  about 80 GiB of host memory available to start; `.\serve.ps1 deepseek41-2card -Advise` plans it on your
  machine first. Where it is not admitted, `deepseek41-2card-oneproc` serves the same model in one process
  (about 61-63 GiB less available while it serves; about 23.8 tokens/s decode and 143-148 prefill). The two
  are not bit-identical on prompts longer than one prefill pass. Both match the four-card profile in
  distribution within a measured numeric tolerance; send `temperature` with each request, and expect greedy
  text to differ between layouts ([known issue 14](win/SUPPORT.md#known-issues)). Windows reads pinned host
  memory in place more slowly than Linux ([known issues](win/SUPPORT.md#known-issues)).
- Hy4-flash IQR-V4 u3, 4 cards, **Preview**: `hy4-4card-dfly` (64K, eight requests, the DFly2 drafter),
  every routed expert on the cards; the pipelined prefill is on by default since 0.3.3 (about a third
  faster prefill from 16K tokens). 2 cards, **Preview**: `hy4-2card` (8K, one request, no drafting),
  the experts that do not fit held in a pinned host pool; `hy4-2card-dfly` (32K, two requests, DFly2)
  is slower on prose than `hy4-2card`. Its licence asks large Model-as-a-Service
  businesses for a separate licence ([Licence and credits](#licence-and-credits)).
- Hy4-flash IQR-V4 u4 (the lowest-KL file), 4 cards, **Preview**: `hy4-4card-dfly-u4`, `hy4-4card-dfly`'s
  settings, the pipelined prefill on as there; about 157 tokens/s combined decode, as u3. 2 cards, **Preview**: `hy4-2card-u4`, `hy4-2card`'s
  settings with a 21,504 MiB pinned host pool; 28.7 tokens/s combined decode (one sequence), against
  47.3 for u3's `hy4-2card`, the faster profile on two cards.

Four community conversions (uncensored or abliterated; not shipped profiles) were loaded and checked on
Windows: [Community containers tested on Windows](win/SUPPORT.md#community-containers-tested-on-windows).

## Deprecated and unsupported models

These model files and profiles do not load in Brilliance 0.4.0. Download the file in the last column
instead; you do not need to convert anything yourself.

`serve.ps1` recognises each one before it loads anything: by its file name, its Hugging Face
repository, or (for a renamed `.rad`) its header. It stops with a message that names what it found,
since when it is not served, and what to use instead. For example:

```text
the profile's model for 'inkling2-mini', D:/models/.../inkling-2-mini-iq8r.rad, is Inkling 2 Mini IQ8R
(StillDeadcode/inkling-2-mini-iq8r: int8 routed experts), which Brilliance has not served since 0.3.2
(Radiance 2.3) (recognised by its name, inkling-2-mini-iq8r.rad).
  Use instead: StillDeadcode/inkling-2-mini-iq4r-v4 (the file inkling-2-mini-iq4r-v4.rad, 14.43 GiB) with
  the profile inkling2-mini-iqr-v4-1card: .\serve.ps1 inkling2-mini-iqr-v4-1card -Fetch -Bus <bus> fetches and serves it.
```

A removed profile name gets the same kind of answer instead of "no profile". A `-Fetch` line that names
one of these files is refused before any download. `bin\radiance.exe` started directly refuses these
files too, with its own reason. For the old Inkling 2 containers it also names the replacement:
"this container carries Inkling 2's DSpark drafter ..., which is not served; ... or download that
conversion, StillDeadcode/inkling-2-mini-iq4r-v4 (inkling-2-mini-iq4r-v4.rad; Brilliance's profile
inkling2-mini-iqr-v4-1card)".

| What you have | Not served since | Use instead |
|---|---|---|
| Inkling 2 Mini IQ8R: `inkling-2-mini-iq8r.rad` from `StillDeadcode/inkling-2-mini-iq8r` (int8 experts). 0.3.1's profile `inkling2-mini-1card` | 0.3.2 (Radiance 2.3) | `inkling-2-mini-iq4r-v4.rad` (14.43 GiB) from [`StillDeadcode/inkling-2-mini-iq4r-v4`](https://huggingface.co/StillDeadcode/inkling-2-mini-iq4r-v4), profile `inkling2-mini-iqr-v4-1card`: `.\serve.ps1 inkling2-mini-iqr-v4-1card -Fetch -Bus <bus>` fetches, checks and serves it |
| Inkling 2 Mini with DSpark: `inkling2-mini-i8-vl-dspark.rad` from `gostar77/inkling2-mini-i8-dspark-radiance` (NVFP4 experts and the release's DSpark drafter). 0.3.1's profile `inkling2-mini-dspark-1card` | 0.3.2 (Radiance 2.3) | The same IQ4R-V4 file and profile |
| Any other Inkling 2 container that carries the release's DSpark drafter (`draft.model_type inkling2_dspark` in what `rad-info` prints) | 0.3.2 (Radiance 2.3) | The same IQ4R-V4 file and profile |
| Brilliance 0.2.2's Qwen3.8-27B containers: `qwen3.8-27b-exl3-6.00bpw-plain.rad` (EXL3), `qwen3.8-27b-fp8.rad` (FP8). 0.2.2's profiles `qwen3.8-27b-exl3`, `qwen3.8-27b-fp8`, `qwen3.8-27b-iq8r` | 0.3.0 | [`StillDeadcode/qwen3.8-27b-iqr-v4`](https://huggingface.co/StillDeadcode/qwen3.8-27b-iqr-v4): `qwen3.8-27b-iq4r-l-v4.rad` (17.42 GiB) with `qwen27-preview`, or `qwen3.8-27b-iq8r-v4.rad` (27.58 GiB) with `qwen27-iq8r-1card` or `qwen27-iq8r-2card` |
| Qwen's block-FP8 checkpoint `Qwen/Qwen3.8-27B-FP8`, and any other checkpoint folder whose `config.json` says `quant_method: fp8` with 128 x 128 blocks | 0.3.0 | For Qwen3.8-27B, the containers in the row above. For another model, its published IQ8R or IQR-V4 `.rad`, or a conversion with an IQ8R recipe (`bin\rad-convert.exe`, CPU only on Windows) |
| Brilliance 0.2.2's Qwen3.8-Flash-Next containers: `qwen3.8-next-flash-fp8-iq4r-moe.rad` and `qwen3.8-next-flash-uncensored-fp8-iq4r-moe.rad`. 0.2.2's profiles `flashnext`, `flashnext-standard`, `flashnext-uncensored`, `flashnext-tp4`, `flashnext-tp2x2` | 0.3.0 | `qwen3.8-next-flash-iqr-v4.rad` (113.32 GiB) from [`StillDeadcode/qwen3.8-next-flash-iqr-v4`](https://huggingface.co/StillDeadcode/qwen3.8-next-flash-iqr-v4), profile `flashnext-2card` (two cards) or `flashnext-4card` (four) |
| Brilliance 0.2.2's DeepSeek-V4.1 profiles `deepseek41`, `deepseek41-tp4`, `deepseek41-tp2x2` | 0.3.0 | `deepseek41-2card` or `deepseek41-4card`, with `deepseek-v4.1-flash-1017-ud-iq1_s-dspark-q8_0.rad` from [`dad-vibes/DeepSeek-V4.1-Flash-1017-UD-IQ1_S-rad`](https://huggingface.co/dad-vibes/DeepSeek-V4.1-Flash-1017-UD-IQ1_S-rad). 0.2.2's DeepSeek-V4.1 containers are not read. `serve.ps1` answers only these profile names here: 0.2.2's DeepSeek file has the same name and repository as bakon3's current uncensored one, so it cannot be told apart by name, and `radiance.exe` refuses it with its own reason |
| Brilliance 0.2.2's GLM-5.3-Flash MXFP4 container `glm-5.3-flash-mxfp4.rad`. 0.2.2's profile `glm53-flash-tp4` | 0.3.0 | `glm53-flash-iqr-v4.rad` (158.94 GiB) from [`animusnull/glm-5.3-flash-iqr-v4`](https://huggingface.co/animusnull/glm-5.3-flash-iqr-v4) with `glm53-flash-4card-ppc` or `glm53-flash-4card` (four cards) |
| Brilliance 0.2.2's Gemma 4 26B-A4B FP8 container `gemma4-26b-a4b-dflash-fp8.rad`. 0.2.2's profile `gemma4-26b-a4b-fp8` | 0.3.0 | No Gemma 4 26B-A4B profile. The profiled Gemma 4 models are `gemma4-31b-a4.rad` (`gemma4-31b-1card`) and `gemma4-12b-i8g.rad` (`gemma4-12b-1card`) |
| A `.rad` of an older format version (from Radiance before 2.x) | 0.3.0 | The model's current container from its repository |
| mikoskinen's EXL3 DeepSeek-V4.1-Flash-1017 container: `deepseek-v4.1-flash-1017-exl3-2.25bpw.rad` from `mikoskinen/DeepSeek-V4.1-Flash-1017-exl3-2.25bpw-rad` | 0.3.3 (Radiance 2.4) | `deepseek-v4.1-flash-1017-uncensored.rad` from [`bakon3/DeepSeek-V4.1-Flash-1017-uncensored-rad`](https://huggingface.co/bakon3/DeepSeek-V4.1-Flash-1017-uncensored-rad) with `deepseek41-2card` or `deepseek41-4card`. Its routed experts use radiance-exl3's format-14 encoding, which Radiance 2.4 removed. The EXL3 Gemma 4 files use the current EXL3-V3 encoding and are not run on Windows cards yet |

Radiance also refuses, at startup and naming the first such weight, any container whose weights are block
FP8, MXFP4, M2XFP4 or ParoQuant ([win/SUPPORT.md](win/SUPPORT.md#find-your-model-file)), except ERNIE-5.5's
MXFP4 routed experts and the MXFP4 in the published containers' DFlash2 drafters, which are served. GGUF files
and other engines' formats are not served. Layouts that do not fit, such as ERNIE-5.5 and GLM-5.3 on two
cards, are in [Not supported and refused](win/SUPPORT.md#not-supported-and-refused).

## Feature parity

Radiance 2.6's features, and where each stands on Windows, from [win/SUPPORT.md](win/SUPPORT.md).

| Radiance 2.6 feature | On Windows | Note |
|---|---|---|
| Chat Completions, Responses, Messages; streaming | **Yes** | Qualified on Qwen3.8-27B and for the tested text APIs on one-card MiniCPM5-2B IQ8R. MiniCPM active decode cancellation is unverified. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) |
| Tools, reasoning | **Yes** | Both are qualified on Qwen3.8-27B. The tested tool APIs are also qualified on one-card MiniCPM5-2B IQ8R. Open WebUI and OpenCode tool round trips pass. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) |
| Grammars and structured output (`response_format`); `/v1/completions`, `/completion`, `/infill` | **Yes** | Checked on Qwen3.8-27B IQ4R-L-V4, one card (2026-11-19), not qualified: json_object, json_schema, GBNF on the completion routes, strict tool schemas. GBNF on chat is refused on Qwen3.8 (use `response_format`); no regex constraint (upstream has none); `/infill` needs fill-in-the-middle tokens, and its text can end in `<\|file_sep\|>` |
| Pictures and video in requests (`image_url`, `video_url`) | **Yes** | Through the bundled FFmpeg 8.1; checked on Qwen3.8-27B. H.264 input is decoded by FFmpeg's built-in decoder, with no H.264 patent licence supplied ([H.264](#h264)) |
| Audio in requests | **Yes** | In an embeddings request (EmbeddingGemma 2) and for transcription (Qwen3-ASR 1.7B, one card) |
| Embeddings (`/v1/embeddings`) | **Yes** | EmbeddingGemma 2, on one card and on the CPU kernels; batches, `dimensions`, base64 |
| Rerank | **Yes** | Nemotron 3.5 Rerank 8B, one card; `/rerank` and `/v1/rerank`, text and picture documents |
| Transcription (`/v1/audio/transcriptions`), realtime | **Yes** | Qwen3-ASR 1.7B, one card; five upload formats, `/v1/realtime` over a WebSocket |
| Speech synthesis (TTS) | **Not supported in 0.4.0** | `/v1/audio/speech`, `/audio/speech` and `/v1/audio/speech/stream` are refused (501; the socket closes 1008) |
| Image generation | **Yes** | SDXL base 1.0 bf16, converted on the CPU from the single-file checkpoint plus CLIP's `tokenizer.json` (9.6 s, 6.39 GiB), on one card; PNG, JPEG and WebP as `b64_json`; `url` refused; seeds repeat; `n` 1-8; about 5.4 s at 1024x1024, 28 steps |
| Video generation | **Qualified with `h264_mf`** | LTX-2.5 distilled IQ8R standalone text and image-reference jobs on one card, including in-progress cancellation. AMD AMF encoding is not yet qualified. MP4s are marked AI-generated in their metadata. [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) · [H.264](#h264) |
| Music generation | **Not supported in 0.4.0** | It shares `/v1/audio/speech`, which the Windows build refuses |
| Multi-model fleet, routing, reload | **Yes** | The Sandbox fleet is **preview**. Switching to LTX on one card produced a VRAM-admission 503. Reload by `POST /admin/reload` or `tools\reload-server.ps1` (Windows' SIGHUP). [RC4 evidence](win/SUPPORT.md#alpha5-rc4-qualification) |
| Model switching | **Yes** | One card visible: by parking. Several cards visible: by unloading and reloading; since 2026-11-18 a reload keeps its VRAM (PAL's resource cache off). Repeated switching at TP2 checked 2026-11-19 (Qwen3.8-Flash-Next and Qwen3.8-27B IQ8R, 40 alternating requests, no memory drift; queued requests and a pinned model's refusal as documented), not qualified. A fleet of several models on more than one card needs `gpu-memory-mib` on each model ([SUPPORT](win/SUPPORT.md), known issue 2) |
| Parking (HIP virtual memory) | **Partial** | On with exactly one device visible: an elastic KV cache, and parking with no host copies. Off with more than one (rocm-systems#13232) |
| Prefix cache, checkpoint snapshots, agent replay | **Yes** | |
| Speculation: DFlash2, MTP | **Yes** | |
| Drafting options (`draft-coupling`, `draft-verify`, `draft-depth: adaptive`, `draft-suffix`) | **Yes** | Checked on Qwen3.8-Flash-Next, two cards (2026-11-19), not qualified: `draft-suffix` can change greedy text at near-ties (rechecked 2026-11-22); the others matched the uncoupled base on the probe. Coupling and the traversal verify also on Qwen3.8-27B's DFlash2. A model that cannot take an option is refused at start, naming why |
| Control vectors | **Yes** | Checked on Qwen3.8-Flash-Next with the shipped vector, two cards (2026-11-19), and on Inkling 2 Mini IQ4R-V4 with the shipped Inkling 2 vector, one card (2026-11-28), not qualified: the per-request field, the `MODEL:NAME` variant, `/admin/control-vector`; on Inkling 2 with speculation off, `off` and `"control_vector": false` gave the same greedy text as no vector. Gemma 4's architecture also applies them (since Radiance 2.3): on Windows its settings start and refuse as documented, but no Gemma 4 vector ships, so steering on it is not checked. Qwen3.8-27B's refuses the setting at start |
| Tensor parallel, 2 cards | **Partial** | Soak-clean when the weights fit the cards; supported when experts are read from host memory on the exact wire (a lost write is re-sent). Long-run stability is unproven on the current Flash-Next profiles. The fastest profile runs with the same protection on lossy wht6. Flash-Next's faster prefill is opt-in (`BRILLIANCE_TP2_PIPELINE=1`). DeepSeek-V4.1 runs, not yet qualified, with experts in host memory (known issue 14). Hy4-flash is a preview. ERNIE-5.5 and GLM-5.3 have no two-card profile ([Not supported and refused](win/SUPPORT.md#not-supported-and-refused)) |
| Tensor parallel, 4 cards | **Partial** | Flash-Next supported with every expert on the cards. Long-run stability is unproven on the current profile; its stops are bounded without CPU load beside them, and a stop beside a large build is untested. DeepSeek-V4.1 runs, not yet qualified, with every routed expert on the cards. Hy4-flash, ERNIE-5.5-Flash-Preview and GLM-5.3-Flash are previews; ERNIE and GLM also run one process a card ([process per card](win/SUPPORT.md#one-process-a-card-process-per-card)) |
| Peer-to-peer between cards | **Not on Windows** | The driver gives no peer access, so collectives go through pinned host memory with `p2p: auto` (the default); `p2p: on` refuses to start ([step 4](#4-start-a-server)) |
| Dashboard | **Yes** | Card load and board power require AMD ADL. The dashboard uses ADL junction temperature when available and falls back to the adapter temperature when Windows supplies it. |
| Diagnose mode | **Yes** | The busy-host warning reads the CPUs' load over a quarter second |
| `rad-convert` | **Partial** | CPU only, by decision; `--gpus` is refused. A real model converted: SDXL, 9.6 s on the CPU |
| `rad-export` (finetune to container) | **Yes** | With Python 3 (`bin\rad-export.cmd`), which runs the package's converter and recipes ([What you need to run it](#what-you-need-to-run-it)) |
| Model fetch by repository id | **Yes** | `hfget.ps1`, with curl.exe and PowerShell |
| Windows service (LocalSystem) | **Preview in 0.4.0** | Host and dry-run setup checks, simulated service controls, and console-mode health, API-key and stop checks. Elevated SCM install, key ACL, graceful stop and detachment, boot and preshutdown, reinstall, and one-restart recovery are unverified. The launcher's no-card guard blocks the no-GPU recovery drill when HIP enumeration succeeds. Start with `-Install -WhatIf`. [Service preview](win/SERVICE.md) |
| `--ngram-placement ram=DIR` | **Partial** | Device tests pass; not run end to end |
| Plugin SDK, out-of-tree plugins | **Partial** | From a source build's install; not in the package. Plugin ABI 48 since 0.4.0 (Radiance 2.6; 0.3.3 and 0.3.4 were 46, 0.3.2 45): a plugin built out of tree against an earlier release must be rebuilt against this one's SDK |
| New in Radiance 2.4: the rotated 4- and 6-bit KV caches (`i4r`, `i6r`), `kv-host-tokens`, a live `max-in-flight`, fleet virtual model ids (`pool`) | **Built, not run** | In the package; not run on Windows cards. ERNIE-5.5-Flash-Preview, also new in 2.4, is a preview on four cards (`ernie55-4card`, `ernie55-4card-ppc`) |
| New in Radiance 2.5: Qwen4-35B-A3B (`qwen4exp_fp8`), the DFlash2 drafter for it, the IQR-V4 and IQ8R recipes, the shared kernel library `libgeneric` | **Preview** for Qwen4-35B-A3B on one and two cards (`qwen4-35b-1card-df2` and the other `qwen4-35b-*` profiles) | `libgeneric.dll` ships beside `libr4d.dll`. The EXL3-V3 plugins left upstream's tree in 2.5 and are no longer in the package |
| New in Radiance 2.6: GPT-OSS and Raon-1 mini, disaggregated prefill (`prefill-model`, handoff parcels), a disk-backed checkpoint store (`checkpoint-dir`), `prefix-cache-save`, copyless residents, a dense layer stager, trunk and attention sharding (`shard-trunk`, `shard-attn`), the scheduler's throughput policy, the CPU tail (`RADIANCE_CPU_TAIL`) | **Built, not run** | In the package, not run on Windows cards; the Windows ports of their file, process and wait calls are built. 2.6's bounded all-reduce scratch is not used on Windows, where the collectives run through Brilliance's host-memory path. The kernel libraries for other cards (libv20, libcdna) are not built for this package |
| Linux `scripts/` (measurement, traces, Docker) | **Not on Windows** | `win/tools` has the Windows tools |
| Cards other than `gfx1201` | **Not on Windows** | The toolchain is pinned to `gfx1201` |
| Tensor parallel, 3 and 8 cards ([docs/TP3.md](docs/TP3.md); eight cards on unequal links, [upstream's guide through 2.4.0](https://codeberg.org/StillDeadcode/radiance/src/tag/v2.4.0/docs/GUIDE.md) section 4.7) | Three cards: ERNIE-5.5-Flash-Preview loaded on three (upstream's split, an experts-only third rank) but its start warned (experts read from the drive, KV tiers off), so it ships on four (`ernie55-4card`); no three-card profile. Eight cards: not run | The test machine has four cards. Flash-Next on three would need its experts tiered to host memory, a layout not run here |
| Streaming KV (`kv-resident`, [upstream's guide through 2.4.0](https://codeberg.org/StillDeadcode/radiance/src/tag/v2.4.0/docs/GUIDE.md) section 4.4.1, [docs/KV-STREAMING.md](docs/KV-STREAMING.md)) | **Not run on Windows** | It needs a model with indexer-selected attention; none has been run here |
| LoRA adapters beside the base model ([upstream's guide through 2.4.0](https://codeberg.org/StillDeadcode/radiance/src/tag/v2.4.0/docs/GUIDE.md) section 4.9.1) | **Not run on Windows** | No adapter has been served here. Folding an adapter into a container with `rad-export` is a separate step |
| Decisions (`/v1/systemone`, `/v1/decisions`; [upstream's guide through 2.4.0](https://codeberg.org/StillDeadcode/radiance/src/tag/v2.4.0/docs/GUIDE.md) section 5.13) | **Not run on Windows** | No decision model has been run here |
| 3-D shapes (Hunyuan3D-2's `/generate`, `/send`, `/status/:uid`; [upstream's guide through 2.4.0](https://codeberg.org/StillDeadcode/radiance/src/tag/v2.4.0/docs/GUIDE.md) section 5.17) | **Not run on Windows** | No shape model has been run here |

[RADIANCE-README.md](RADIANCE-README.md) and upstream's guide ([docs/GUIDE.md](docs/GUIDE.md)) are upstream's
own: their model lists and timings are upstream's, measured on Linux. A feature they describe that this table
does not list has not been run on Windows.

## From Brilliance 0.2.2

- **Models:** 0.2.2's containers do not load; download the current ones
  ([Deprecated and unsupported models](#deprecated-and-unsupported-models) names each one's replacement).
- **Configuration:** a YAML file (`--config`), as upstream's; `serve.ps1 <profile>` replaces 0.2.2's launcher
  flags. `--check` validates a file without loading.
- **Windows service (preview):** `serve.ps1 -Install` now uses a YAML profile. The installer is designed
  to put the API key in a protected file and pass the file path on the command line. See the
  verification status in [SERVICE.md](win/SERVICE.md).
- **Stopping:** Ctrl-C / Ctrl-Break drain, as in 0.2.2; never end a working server from Task Manager.

## Building from source

From PowerShell, with the build prerequisites [above](#what-you-need-to-build-from-source):

```powershell
git clone https://github.com/adamczhang/Brilliance.git
cd Brilliance
powershell -NoProfile -ExecutionPolicy Bypass -File win\setup.ps1                     # check the machine; fetch the pinned toolchain
powershell -NoProfile -ExecutionPolicy Bypass -File win\build.ps1 -Flavor hip -Test   # the GPU build and its tests
powershell -NoProfile -ExecutionPolicy Bypass -File win\package.ps1                   # build-win\hip -> dist\Brilliance-<version>-<sha>-win64.zip
```

- `setup.ps1 -CheckOnly` reports and changes nothing. It is safe to re-run.
- `build.ps1` makes its own process a build shell (`win\env.ps1`). `-Flavor host` (the default) builds the
  host backend, every tool, plugin and test that needs no card; `-Flavor hip` the GPU build. `-Test` runs the
  test gate.
- `package.ps1` packages a build that is current; it does not build. Run on `build-win\host`
  (`-BuildDir build-win\host`), it makes the CPU package.

## Documentation

| | |
|---|---|
| [REFERENCE.md](REFERENCE.md) | every setting: the profile's YAML keys, the scripts' parameters, the tools' flags and every environment variable, each with its default, values and who should change it |
| [win/SUPPORT.md](win/SUPPORT.md) | models and card counts, upstream's features on Windows, the known issues, and what changes from 0.2.2 |
| [win/PREVIEW.md](win/PREVIEW.md) | the package's quick start, first requests, client settings and known limits |
| [win/SERVICE.md](win/SERVICE.md) | Windows service preview, expected behavior and qualification steps |
| [win/TERMS-OF-USE.md](win/TERMS-OF-USE.md) | the terms-of-use template the server shows at `/terms`, to adopt before serving other people |
| [win/licenses/THIRD-PARTY.md](win/licenses/THIRD-PARTY.md) | every third-party DLL and library in the package, its licence and source |
| [tools/STACKS.md](win/tools/stacks/README.md) | reading a server that stopped making progress (`brl-stacks`) |
| [RADIANCE-README.md](RADIANCE-README.md), [docs/](docs/) | upstream Radiance's README and documentation, unchanged. They describe the Linux build's install, service, plugin and stop commands. On Windows, the stall watch can log a stall and return 503 from `/health`. The process stays up, so use `bin\brl-stacks.exe` to inspect it. Use [docs/GUIDE.md](docs/GUIDE.md) for the YAML keys and the HTTP API's request fields, within the Windows limits in [win/SUPPORT.md](win/SUPPORT.md). Its `curl` examples are written for a Linux shell and the model name `m`. In Windows PowerShell, pass the body as shown in [step 5](#5-send-a-first-request) with your model's name to preserve the JSON quotes. |

## Licence and credits

Brilliance is a fork of [Radiance](https://codeberg.org/StillDeadcode/radiance), the C++/HIP inference engine
by **Deadcode and the radiance contributors**. The engine, its kernels, its model plugins and the `.rad` format
are theirs; Brilliance adds the Windows port. To support the development of Radiance:
[Patreon](https://patreon.com/StillDeadCode).

- **Licence:** [Apache-2.0](LICENSE), as upstream's. Keep [NOTICE](NOTICE) with any copy or derivative: it
  credits Radiance's authors and lists the third-party code the engine includes.
- **The package's third-party components** carry their own licences. Their texts are in
  [win/licenses](win/licenses/) (in the package, `share\doc\radiance\third_party`), indexed by
  [THIRD-PARTY.md](win/licenses/THIRD-PARTY.md). FFmpeg is under the LGPL (2.1 or later) and linked
  dynamically.
- **AMD's Windows HIP runtime.** The package includes AMD's `amdhip64_7.dll` from the ROCm Core SDK.
  It carries the Windows interop EULA and the open-source component notices. The distribution basis
  for the complete AMD Windows HIP runtime DLL remains unresolved. See
  [AMD's Windows HIP distribution terms](win/licenses/THIRD-PARTY.md#amds-windows-hip-distribution-terms).
- **H.264:** what ships and what does not is in [H.264](#h264) below.
- **Model weights** are not covered by these licences: each keeps the licence of the model it was converted
  from. [PREVIEW.md](win/PREVIEW.md), "What is in this package", lists the served models' licences.
  - **LTX-2.5 (video)** is under Lightricks' LTX-2.x Community License Agreement. Its Hugging Face repository
    is gated: each user accepts the licence there with their own account.
  - Entities with US$10M or more a year in revenue need a paid licence from Lightricks for any use other than
    a Non-Commercial Purpose.
  - Its use restrictions (section 4 and Attachment A) cover the videos too, and must be passed on to anyone
    you serve.
  - Generated videos must be disclosed as machine generated. Brilliance marks each MP4 so in its metadata;
    keep that marking.
  - [win/TERMS-OF-USE.md](win/TERMS-OF-USE.md), the template the server shows at `/terms`, carries the use
    restrictions to pass on ([Serve the local network](#7-serve-the-local-network)).
  - **Hy4-flash** is under Tencent's Hy License 1.0, derived from Apache 2.0: a Model-as-a-Service business
    with more than US$50 million a year in revenue, or a product with more than 100 million monthly active
    users, needs a separate licence from Tencent first; use solely for internal purposes is excepted.
- **The Hy4-flash port** (its architecture, kernels and the scheduler, placement and drafting work that came
  with it) comes from [Code000-211/RadianceHy4Flash](https://github.com/Code000-211/RadianceHy4Flash), a
  radiance fork by Code000 and its contributors, under Apache-2.0; [NOTICE](NOTICE) records it.

Thanks to **Roberto Franchetti** for one-to-one testing of Brilliance 0.2 on a four-R9700 machine of their
own. Those runs traced the earlier port's pinned-memory limit to the integrated GPU left visible to the
runtime.

### H.264

What ships for H.264 ([THIRD-PARTY.md, "H.264"](win/licenses/THIRD-PARTY.md#h264), has the whole of it):

- **No H.264 encoder implementation ships in Brilliance 0.4.0.** OpenH264 and x264 are not included.
- **The bundled FFmpeg keeps exactly two H.264 encoders**, both thin wrappers over encoders their makers
  license:
  - `h264_amf`: AMD's hardware encoder, through AMF, whose runtime comes with the AMD driver;
  - `h264_mf`: Windows' Media Foundation encoder. Windows "N" editions lack it unless Microsoft's Media
    Feature Pack is installed.

  Any H.264 output goes only through these two, AMD's first. The encoder vendors' licences are what cover
  H.264 output through their encoders; this is not legal advice from the project.
- **Video generation** writes H.264 only through AMD's (`h264_amf`), else Windows' (`h264_mf`) licensed
  encoders, and so does image to video's first-frame round trip. It works on one card and is not yet
  qualified. `h264_amf` encodes on the first display adapter Windows lists: on a machine with an AMD
  integrated GPU, the integrated GPU, not the card that runs the model.
- **Speech synthesis (TTS) is not supported** in 0.4.0; its endpoint answers 501. Music
  generation, which shares that endpoint, is not served either (no model yet); it writes WAV
  or raw PCM and needs no encoder.
- **Decoding H.264 input** (video sent in requests) uses FFmpeg's built-in decoder. H.264 decoding is
  patent-encumbered, and no H.264 patent licence is supplied.
- **The LGPL source** of the bundled FFmpeg is the recipe in [win/ffmpeg](win/ffmpeg/) plus two assets of the
  [v0.3.0-alpha.1 release](https://github.com/adamczhang/Brilliance/releases/tag/v0.3.0-alpha.1): the FFmpeg
  zip, pinned by its SHA-256, whose `source\` folder holds the recipe and patches, and FFmpeg's own `n8.1.3`
  source archive.
