<!--
  Project: Wyrm OS
  Date: 2026-11-25
  Authors: kwan, oda, sokpheng001
-->

# Wyrm OS — Research Foundations

Papers that guide how Wyrm OS is designed and optimized. We take **ideas** from them, never code
(see [CONTRIBUTING.md](../CONTRIBUTING.md) §1). When a design follows a paper, cite it in a code comment.

Every entry was checked against a live page (arXiv, USENIX, NeurIPS, IEEE, or an author or university copy).
Add only verified papers with real links.

## How the research shapes Wyrm OS

Wyrm OS is two systems in one: a **normal OS** (kernel, processes, files, desktop) and an **AI system**
(a local model that runs as an OS service). The papers map onto both halves:

| Wyrm OS subsystem | Roadmap phase | Key papers | Design decision we take from them |
|---|---|---|---|
| Kernel scope | All | Liedtke 1995 | Keep in the kernel only what *must* be there (minimality principle) |
| IPC and syscalls | 4 | Liedtke 1993, Heiser & Elphinstone 2016 | Short messages in registers, direct process switch, no IPC timeouts |
| Permissions | 4 | seL4, EROS, Capsicum, Roesner 2012 | Capabilities: a process can only use what it was handed; the user grants access through normal UI actions (no pop-up spam) |
| Memory | 3 | Navarro 2002, TPP 2023 | 2 MB block mappings for big data (AI model weights); hot/cold page tiers |
| Multicore | 7 | Multikernel 2009 | Per-core state, message passing between cores |
| Scheduling | 4, 7 | ghOSt 2021 | Policy can live in user space; AI work yields to the interactive desktop |
| AI service | 7+ | AIOS, MemGPT, Ge 2023, vLLM | LLM as a scheduled, permission-checked system service; paged context and KV cache |
| On-device inference | 7+ | GPTQ, AWQ, LLM.int8(), LLM in a Flash, PowerInfer, MobileLLM | 4-bit models; stream weights from flash when RAM is small; under-1B models for the low tier |
| Semantic file index | 7+ | Gifford 1991, HNSW, Product Quantization, DiskANN | Search by meaning exposed as virtual folders; compressed vectors so the index fits in tens of MB |

## Top 5 to read first

1. **Liedtke, "On µ-Kernel Construction" (1995).** It decides what belongs in the kernel at all.
2. **Klein et al., seL4 (2009) + Heiser & Elphinstone (2016).** Capability and IPC design, plus 20 years of lessons.
3. **Alizadeh et al., "LLM in a Flash" (2024).** The core technique for "AI scales with RAM".
4. **Mei et al., AIOS (2024/2025).** The most concrete design for an LLM as a system service.
5. **Gifford et al., "Semantic File Systems" (1991).** Meaning-based search through normal file interfaces.

## 1. Microkernel design and fast IPC

- **Improving IPC by Kernel Design**, J. Liedtke. SOSP 1993. [PDF](https://rcs.uwaterloo.ca/papers/l4.pdf)
  The IPC fast-path recipe: register messages, direct switch, cache/TLB-aware layout. Use it for our AArch64 syscall/IPC path (Phase 4).
- **On µ-Kernel Construction**, J. Liedtke. SOSP 1995. [PDF](https://flint.cs.yale.edu/cs428/doc/p237-liedtke.pdf)
  The minimality principle; address spaces built from grant / map / flush. Use it to scope the kernel API.
- **seL4: Formal Verification of an OS Kernel**, G. Klein et al. SOSP 2009. [PDF](https://trustworthy.systems/publications/papers/Klein_EHACDEEKNSTW_09.pdf)
  A small capability microkernel; the model for our capability spaces and untyped-memory design (ideas only).
- **L4 Microkernels: The Lessons from 20 Years of Research and Deployment**, G. Heiser, K. Elphinstone. ACM TOCS 34(1), 2016. [Abstract](https://trustworthy.systems/publications/nictaabstracts/Heiser_Elphinstone_16.abstract)
  Which L4 ideas survived and which were dropped. Read before freezing the IPC ABI.

## 2. Alternative kernel structures

- **Exokernel: An Operating System Architecture for Application-Level Resource Management**, D. Engler, M. F. Kaashoek, J. O'Toole. SOSP 1995. [PDF](https://pdos.csail.mit.edu/6.1810/2019/readings/engler95exokernel.pdf)
  Lets the AI service manage its own memory and accelerators directly instead of through generic layers.
- **The Multikernel: A New OS Architecture for Scalable Multicore Systems**, A. Baumann et al. SOSP 2009. [PDF](https://pdos.csail.mit.edu/6.828/2010/readings/barrelfish_sosp09.pdf)
  Per-core kernels with message passing; guides SMP on the Pi's 4 cores (Phase 10).
- **Unikernels: Library Operating Systems for the Cloud**, A. Madhavapeddy et al. ASPLOS 2013. [PDF](https://sites.cs.ucsb.edu/~rich/class/cs270/papers/unikernel.pdf)
  Sealed single-purpose images; a model for an isolated "inference appliance" or driver servers.

## 3. Capability-based security and least privilege

- **EROS: A Fast Capability System**, J. Shapiro et al. SOSP 1999. [PDF](https://courses.cs.washington.edu/courses/cse551/19wi/readings/eros-sosp99.pdf)
  A pure capability OS can be as fast as a conventional one.
- **Capsicum: Practical Capabilities for UNIX**, R. Watson et al. USENIX Security 2010. [Page](https://www.usenix.org/conference/usenixsecurity10/capsicum-practical-capabilities-unix)
  Capability mode and capability file descriptors; a blueprint for sandboxing real desktop apps.
- **User-Driven Access Control: Rethinking Permission Granting in Modern Operating Systems**, F. Roesner et al. IEEE S&P 2012. [PDF](https://homes.cs.washington.edu/~yoshi/papers/udac-oakland2012.pdf)
  A genuine user action grants the capability (no permission prompts); fits our desktop and plain-language shell.

## 4. LLM-as-OS and AI agent operating systems

- **AIOS: LLM Agent Operating System**, K. Mei et al. COLM 2025 (arXiv 2024). [arXiv](https://arxiv.org/abs/2403.16971)
  An agent kernel with an LLM scheduler, context switching, memory manager and access control: the template for our AI service API.
- **MemGPT: Towards LLMs as Operating Systems**, C. Packer et al. arXiv 2023. [arXiv](https://arxiv.org/abs/2310.08560)
  Pages LLM context between main and external memory; fits long assistant memory into the small context windows of models that run in 512 MB–2 GB.
- **LLM as OS, Agents as Apps: Envisioning AIOS, Agents and the AIOS-Agent Ecosystem**, Y. Ge et al. arXiv 2023. [arXiv](https://arxiv.org/abs/2312.03815)
  LLM = kernel, context = memory, tools = devices, language = programming interface; guides the "OS explains what apps are doing" layer.

## 5. Efficient on-device LLM inference

- **GPTQ: Accurate Post-Training Quantization for Generative Pre-trained Transformers**, E. Frantar et al. ICLR 2023. [arXiv](https://arxiv.org/abs/2210.17323)
- **AWQ: Activation-aware Weight Quantization for LLM Compression and Acceleration**, J. Lin et al. MLSys 2024. [arXiv](https://arxiv.org/abs/2306.00978)
- **LLM.int8(): 8-bit Matrix Multiplication for Transformers at Scale**, T. Dettmers et al. NeurIPS 2022. [arXiv](https://arxiv.org/abs/2208.07339)
  The three quantization papers: 4-bit models for small-RAM tiers; outlier handling for our int8 NEON kernels.
- **LLM in a Flash: Efficient Large Language Model Inference with Limited Memory**, K. Alizadeh et al. ACL 2024. [arXiv](https://arxiv.org/abs/2312.11514)
  Runs models larger than RAM by streaming sparse weights from flash: a storage + virtual-memory co-design the OS owns.
- **PowerInfer: Fast Large Language Model Serving with a Consumer-grade GPU**, Y. Song et al. SOSP 2024. [arXiv](https://arxiv.org/abs/2312.12456)
  and **PowerInfer-2: Fast LLM Inference on a Smartphone**, Z. Xue et al. arXiv 2024. [arXiv](https://arxiv.org/abs/2406.06282)
  Hot/cold neuron locality; a model for an OS-aware inference runtime on Pi-class hardware.
- **MobileLLM: Optimizing Sub-billion Parameter Language Models for On-Device Use Cases**, Z. Liu et al. ICML 2024. [arXiv](https://arxiv.org/abs/2402.14905)
  Picks and sizes the default model for the lowest AI tier.

## 6. Semantic file systems and low-memory vector search

- **Semantic File Systems**, D. Gifford et al. SOSP 1991. [PDF](https://web.mit.edu/6.826/www/notes/HO13.pdf)
  Attribute extractors plus virtual directories; our semantic index replaces the extractors with embeddings.
- **Efficient and Robust Approximate Nearest Neighbor Search Using HNSW Graphs**, Yu. Malkov, D. Yashunin. IEEE TPAMI 2020. [arXiv](https://arxiv.org/abs/1603.09320)
  The in-RAM vector index for 4–8 GB devices.
- **Product Quantization for Nearest Neighbor Search**, H. Jégou et al. IEEE TPAMI 2011. [PDF](https://hal.archives-ouvertes.fr/file/index/docid/825085/filename/jegou_pq_postprint.pdf)
  Compressed vectors, so the index fits on 512 MB devices.
- **DiskANN: Fast Accurate Billion-point Nearest Neighbor Search on a Single Node**, S. Jayaram Subramanya et al. NeurIPS 2019. [Page](https://proceedings.neurips.cc/paper/2019/hash/09853c7fb1d3f8ee67a61b6bf4a7f8e6-Abstract.html)
  Index on SD/NVMe storage with compressed vectors in RAM, for low-RAM tiers.

## 7. Memory management and scheduling for mixed AI + interactive work

- **Efficient Memory Management for Large Language Model Serving with PagedAttention** (vLLM), W. Kwon et al. SOSP 2023. [arXiv](https://arxiv.org/abs/2309.06180)
  OS-style paging for the AI service's KV cache; shared prompt prefixes across shell sessions.
- **Practical, Transparent Operating System Support for Superpages**, J. Navarro et al. OSDI 2002. [Page](https://www.usenix.org/conference/osdi-02/practical-transparent-operating-system-support-superpages)
  Huge-page mappings for model weights to cut TLB misses (Phase 3).
- **TPP: Transparent Page Placement for CXL-Enabled Tiered-Memory**, H. Al Maruf et al. ASPLOS 2023. [arXiv](https://arxiv.org/abs/2206.02878)
  Hot/cold page tiers; adapt to DRAM → compressed RAM → flash.
- **ghOSt: Fast & Flexible User-Space Delegation of Linux Scheduling**, J. T. Humphries et al. SOSP 2021. [Page](https://research.google/pubs/ghost-fast-and-flexible-user-space-delegation-of-linux-scheduling/)
  User-space scheduling policy, so AI threads yield to the interactive desktop without kernel changes.

## 8. Wi-Fi (research note, 2027-01-01)

Wi-Fi is the last way onto a network the roadmap lists. It differs from the Ethernet
cards done so far in three ways, each of which needs a decision before code is written.

1. **No register manuals.** Intel (the chips in most laptops, including the owner's ASUS),
   MediaTek (MT7921/MT7922) and Realtek (RTL8852/RTL8922) publish product briefs with
   features and pins, not the registers and host interface a driver programs. The only
   detailed descriptions are in other systems' drivers, whose register headers carry
   those projects' licences. CONTRIBUTING.md §1 rules that out as a source, as it did for
   the Pi 4 RNG. A driver needs either a manual from a vendor or the owner's decision on
   what may be read.
2. **Closed firmware.** Each of these chips runs its own firmware, loaded by the driver
   at start. Intel's is packaged as "redistributable, no modification permitted"; the Pi
   4's Wi-Fi chip (Cypress/Infineon CYW43455 on SDIO) uses Broadcom licence terms under
   which shipping the file outside a kernel or device image is not clearly allowed. So
   Wyrm OS would load a file the user provides (or one downloaded once, with consent)
   rather than ship it, and the file runs code we cannot read on a chip with access to
   memory unless the IOMMU limits it: a privacy cost docs/VISION.md should weigh.
3. **Security protocols from public standards, with classical crypto.** The parts above
   the chip are open: IEEE 802.11 frames, the WPA2 four-way handshake (PBKDF2 with
   HMAC-SHA-1, the 802.11 PRF, AES key wrap), CCMP (AES-CCM) and WPA3-Personal's SAE
   handshake. SAE runs on elliptic-curve groups (P-256 is the common one) with the
   hash-to-element method the Wi-Fi Alliance now requires; protected management frames
   are mandatory in WPA3. None of this is post-quantum, and there is no post-quantum
   option in the standard, so Wi-Fi would be an exception to docs/SECURITY.md §7 in the
   same way a TLS server's certificates are. Needs AES first (on the crypto roadmap).

What does not need Wi-Fi: virtual machines always show the guest an Ethernet card
(the first version's target is VMware), and USB Ethernet adapters (ECM done, NCM under
way) get a real laptop online with a cable or a dongle.

Proposed steps, in roadmap order: (a) AES-128/256 and AES-CCM, then the WPA2 key
derivation and four-way handshake and SAE with hash-to-element, all host-tested against
the standards' own test vectors, with no chip involved; (b) one chip family's driver,
once point 1 is decided (the Intel family in the owner's laptop first); (c) loading the
user's firmware file from the boot volume, with the chip behind the IOMMU; (d) scanning,
joining a network and a Wi-Fi panel in Settings (UI samples first).

Sources: [Wi-Fi Alliance WPA3 specification v3.4](https://www.wi-fi.org/system/files/WPA3%20Specification%20v3.4.pdf);
[Dragonblood: a security analysis of WPA3's SAE handshake](https://papers.mathyvanhoef.com/dragonblood.pdf), M. Vanhoef and E. Ronen, IEEE S&P 2020;
[Aruba: WPA3-Personal (H2E, PMF)](https://arubanetworking.hpe.com/techdocs/aos/wifi-design-deploy/security/modes/wpa3-personal/);
[MediaTek MT7921 product brief](https://i.mediatek.com/hubfs/MediaTek%20Assets/Pdfs/Genio%20Documents/MT7921LEN-Product_Brief_202308.pdf);
[linux-firmware packaging of iwlwifi ("redistributable, no modification permitted")](https://git.almalinux.org/rpms/linux-firmware/raw/commit/f11baa77ae83d86df1d75cc8330253f9dea2a17a/linux-firmware.spec);
[Broadcom on the Cypress firmware licence](https://lore.kernel.org/linux-firmware/23ee29eb-12e2-16ac-3a6d-aca40a652459@broadcom.com/).
