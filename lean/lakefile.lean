/-
  TinyEXR - Lean 4 formalization of the OpenEXR file format.

  lakefile for the `ExrSpec` package. Depends on mathlib (pinned to the
  toolchain-matched v4.35.0 tag); the prebuilt olean cache is fetched with
  `lake exe cache get` (see `make lean-check`).

  Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
  SPDX-License-Identifier: BSD-3-Clause
-/
import Lake
open Lake DSL

package exrSpec where
  -- Formalization artifact; proofs must stay sorry-free.
  leanOptions := #[⟨`warningAsError, true⟩]

require mathlib from git
  "https://github.com/leanprover-community/mathlib4.git" @ "v4.35.0"

@[default_target]
lean_lib ExrSpec where
  globs := #[`ExrSpec, `Exr.+, `Texcomp.+, `Tocio.+, `Tir.+, `Math.+]

/-- B44 perceptual table boundary differential checker (C vs Lean). -/
lean_exe b44tablecheck where
  root := `B44TableCheck

/-- Texcomp float-output decompress differential checker (C vs Lean). -/
lean_exe tcfloatdeccheck where
  root := `TexcompFloatDecCheck

/-- Shared libm-free math differential checker (C vs Lean). -/
lean_exe mathcheck where
  root := `MathCheck

/-- BC5 image-compressor differential checker (C vs Lean). -/
lean_exe tcbc5encimgcheck where
  root := `TexcompBc5EncCheck

/-- BC4/BC5 full-image differential checker (C vs Lean). -/
lean_exe tcbcimgcheck where
  root := `TexcompBcImgCheck

/-- Tocio loader-bounds differential checker (C vs Lean). -/
lean_exe tocioboundscheck where
  root := `TocioBoundsCheck

/-- Tir streaming state-machine differential checker (C vs Lean). -/
lean_exe tirstreamcheck where
  root := `TirStreamCheck

/-- Spectral-EXR layout differential checker (C vs Lean). -/
lean_exe spectralcheck where
  root := `SpectralCheck

/-- OpenEXR ZSTD chunk-layout differential checker (C vs Lean). -/
lean_exe zstdcheck where
  root := `ZstdCheck

/-- ZSTD payload-internal frame/block framing differential checker. -/
lean_exe zstdpayloadcheck where
  root := `ZstdPayloadCheck

lean_exe zstdseqcheck where
  root := `ZstdSeqCheck

/-- ZSTD Huffman direct-weight tree-description differential checker. -/
lean_exe zstdhuffcheck where
  root := `ZstdHuffCheck

/-- ZSTD FSE normalized-count / decoding-table differential checker. -/
lean_exe zstdfsecheck where
  root := `ZstdFseCheck

/-- ZSTD Huffman single-stream literal decoder differential checker. -/
lean_exe zstdhufstreamcheck where
  root := `ZstdHuffStreamCheck

/-- Spectral-Fourier validation/resource-guard differential checker. -/
lean_exe spectralfouriercheck where
  root := `SpectralFourierCheck

/-- Lossless JPEG XL EXR framing/rounding differential checker. -/
lean_exe jxlcheck where
  root := `JxlCheck

/-- JPEG XL container codestream extraction differential checker. -/
lean_exe jxlcontainercheck where
  root := `JxlCodestreamCheck

/-- JPEG XL bit reader/U32/U64/size-header differential checker. -/
lean_exe jxlbitscheck where
  root := `JxlBitsCheck

lean_exe jxlentropycheck where
  root := `JxlEntropyCheck

lean_exe jxlmodularcheck where
  root := `JxlModularCheck

lean_exe jxlstreamcheck where
  root := `JxlStreamCheck

lean_exe jxlimagecheck where
  root := `JxlImageHeaderCheck

lean_exe jxltoccheck where
  root := `JxlTocCheck

lean_exe jxldecodecheck where
  root := `JxlDecodeCheck

lean_exe jxlmatreecheck where
  root := `JxlMaTreeCheck

lean_exe jxlpredictcheck where
  root := `JxlPredictorCheck

lean_exe jxlpalettecheck where
  root := `JxlPaletteCheck

lean_exe jxlweightcheck where
  root := `JxlWeightedCheck

lean_exe jxlpropscheck where
  root := `JxlPropsCheck

lean_exe jxlchannelcheck where
  root := `JxlChannelCheck

lean_exe jxltransformscheck where
  root := `JxlTransformsCheck

lean_exe jxlrlecheck where
  root := `JxlRleCheck

lean_exe jxlwpfastcheck where
  root := `JxlWpFastCheck

lean_exe jxlchannelfullcheck where
  root := `JxlDecodeChannelsCheck

lean_exe jxlplaincheck where
  root := `JxlPlainCheck

lean_exe jxlstreamsetupcheck where
  root := `JxlStreamSetupCheck

lean_exe spectralroundcheck where
  root := `SpectralRoundCheck

/-- Spectral Fourier numerical transform differential checker. -/
lean_exe spectralfouriertransformcheck where
  root := `SpectralFourierTransformCheck

/-- Lossy JPEG XL v3 colour framing differential checker. -/
lean_exe jxllossycheck where
  root := `JxlLossyCheck

/-- JPEG XL VarDCT header/descriptor differential checker. -/
lean_exe jxlvardctcheck where
  root := `JxlVarDctCheck

/-- Extended ZSTD layout (origin/sampling/deep/table) differential checker. -/
lean_exe zstdlayoutcheck where
  root := `ZstdLayoutCheck

/-- PIZ 14-bit fast Huffman table differential checker. -/
lean_exe pizfastcheck where
  root := `PizFastCheck

/-- DEFLATE fast-table/fast-loop differential checker. -/
lean_exe deflatefastcheck where
  root := `DeflateFastCheck

/-- Spectral Fourier transcendental polynomial differential checker. -/
lean_exe spectraltranscendcheck where
  root := `SpectralTranscendCheck

/-- Tile-geometry ceil-div differential checker (C vs Lean). -/
lean_exe tilegeomcheck where
  root := `TileGeomCheck

/-- Mipmap level-dimension differential checker (C vs Lean). -/
lean_exe mipcheck where
  root := `MipCheck

/-- Image-budget byte-size differential checker (C vs Lean). -/
lean_exe imagebudgetcheck where
  root := `ImageBudgetCheck

/-- Tocio codegen-semantics differential checker (C vs Lean). -/
lean_exe tociocgsemcheck where
  root := `TocioCodegenSemCheck

/-- Tocio matrix/LUT model differential checker (C vs Lean). -/
lean_exe tociomodelcheck where
  root := `TocioModelCheck

/-- Reader-state latch/ownership differential checker (C vs Lean). -/
lean_exe readerstatecheck where
  root := `ReaderStateCheck

/-- Shared header-validator differential checker (C vs Lean). -/
lean_exe headervalidatecheck where
  root := `HeaderValidateCheck

/-- DEFLATE stored/fixed-Huffman differential checker (C vs Lean). -/
lean_exe deflatecheck where
  root := `DeflateCheck

/-- DEFLATE encoder LZ77 differential checker (C vs Lean). -/
lean_exe deflateenccheck where
  root := `DeflateEncCheck

/-- B44/B44A perceptual table interior differential checker (C vs Lean). -/
lean_exe b44interiorcheck where
  root := `B44InteriorCheck

/-- JPH wrapper differential checker (C vectors vs Lean model). -/
lean_exe jphcheck where
  root := `JphCheck

/-- Structural conformance checker (machine-readable report). -/
lean_exe exrcheck where
  root := `ExrCheck

/-- Seeded generator of well-formed structural EXR files. -/
lean_exe exrgen where
  root := `ExrGen

/-- Codec test-vector generator for the differential harness. -/
lean_exe codecgen where
  root := `CodecGen

/-- BC6H differential checker (C vectors vs Lean decoder). -/
lean_exe bc6hcheck where
  root := `Bc6hCheck

/-- BC7 differential checker (C vectors vs Lean decoder). -/
lean_exe bc7check where
  root := `Bc7Check

/-- BC1/BC3/BC5 differential checker (C vectors vs Lean decoder). -/
lean_exe bc135check where
  root := `Bc135Check

/-- ETC2/EAC differential checker (C vectors vs Lean decoder). -/
lean_exe etc2check where
  root := `Etc2Check

/-- ASTC differential checker (C vectors vs Lean decoder). -/
lean_exe astccheck where
  root := `AstcCheck

/-- ASTC HDR differential checker (C vectors vs Lean decoder). -/
lean_exe astchdrcheck where
  root := `AstcHdrCheck

/-- ASTC HDR endpoint pack differential checker (C vectors vs Lean). -/
lean_exe astcpackcheck where
  root := `AstcPackCheck

/-- ASTC dual RGBA block encoder differential checker. -/
lean_exe astcdualcheck where
  root := `AstcDualCheck

/-- ASTC partition RGB block encoder differential checker. -/
lean_exe astcpartenccheck where
  root := `AstcPartencCheck

/-- ASTC LDR block encoder differential checker. -/
lean_exe astcldrcheck where
  root := `AstcLdrCheck

/-- ASTC UASTC LDR block encoder differential checker. -/
lean_exe astcuastccheck where
  root := `AstcUastcCheck

/-- ASTC HDR block encoder differential checker. -/
lean_exe astchdrenccheck where
  root := `AstcHdrEncCheck

/-- ASTC HDR image-level encoder differential checker. -/
lean_exe astchdrimgcheck where
  root := `AstcHdrImgCheck

/-- ASTC LDR image-level compress driver checker (C writer vs Lean model). -/
lean_exe astcldrimgcheck where
  root := `AstcLdrImgCheck

/-- ASTC LDR image-level decoder checker (C writer vs Lean model). -/
lean_exe astcldrdeccheck where
  root := `AstcLdrDecCheck

/-- texcomp "uni" container checker (C writer vs Lean model). -/
lean_exe unicheck where
  root := `UniCheck

/-- texcomp "uni" BC1/BC7 transcode checker (C vs Lean model). -/
lean_exe unitranscodecheck where
  root := `UniTranscodeCheck

/-- ETC2 RGB / EAC alpha block-encoder checker (C vs Lean model). -/
lean_exe etc2enccheck where
  root := `Etc2EncCheck

/-- DDS/KTX header byte-layout checker (C writers vs Lean model). -/
lean_exe ddsktxcheck where
  root := `DdsKtxCheck

/-- BC1 encoder differential checker (C vectors vs Lean encoder). -/
lean_exe bc1enccheck where
  root := `Bc1EncCheck

/-- BC4/BC5 encoder differential checker (C vectors vs Lean encoder). -/
lean_exe bc4enccheck where
  root := `Bc4EncCheck

/-- ASTC colour-quantizer differential checker (C vectors vs Lean model). -/
lean_exe astcquantcheck where
  root := `AstcQuantCheck

/-- BC7 pack/palette differential checker (C vectors vs Lean encoder). -/
lean_exe bc7packcheck where
  root := `Bc7PackCheck

/-- BC7 mode-6 encoder differential checker (C vectors vs Lean encoder). -/
lean_exe bc7m6check where
  root := `Bc7Mode6Check

/-- BC7 per-mode candidate differential checker (C vectors vs Lean). -/
lean_exe bc7seedcheck where
  root := `Bc7SeedCheck

/-- BC7 full block-encoder differential checker (C vectors vs Lean). -/
lean_exe bc7enccheck2 where
  root := `Bc7EncCheck

/-- BC6H encoder kernel differential checker (C vectors vs Lean). -/
lean_exe bc6hkerncheck where
  root := `Bc6hKernCheck

/-- BC6H mode-0 encoder differential checker (C vectors vs Lean). -/
lean_exe bc6hm0check where
  root := `Bc6hMode0Check

/-- tir axis-measure differential checker (C vs Lean). -/
lean_exe tircheck where
  root := `TirCheck

/-- tir scalar-kernel differential checker (C vs Lean). -/
lean_exe tirkernelcheck where
  root := `TirKernelCheck

/-- Correctly-rounded sqrtf differential checker (C vs Lean). -/
lean_exe sqrtcheck where
  root := `SqrtCheck

/-- BC6H mode-12/13 encoder differential checker (C vectors vs Lean). -/
lean_exe bc6hm1213check where
  root := `Bc6hM1213Check

/-- BC6H mode-2/3/4 encoder differential checker (C vectors vs Lean). -/
lean_exe bc6hm234check where
  root := `Bc6hM234Check

/-- BC6H mode-6/7/8 encoder differential checker (C vectors vs Lean). -/
lean_exe bc6hm678check where
  root := `Bc6hM678Check

/-- BC6H mode-1/9 encoder differential checker (C vectors vs Lean). -/
lean_exe bc6hm19check where
  root := `Bc6hM19Check

/-- BC6H signed (`sf16`) encoder differential checker (C vectors vs Lean). -/
lean_exe bc6hsf16check where
  root := `Bc6hSf16Check

/-- BC6H per-block mode-selection differential checker (C vectors vs Lean). -/
lean_exe bc6hblockcheck where
  root := `Bc6hBlockCheck

/-- BC7 RDO pass differential checker (C vectors vs Lean). -/
lean_exe bc7rdocheck where
  root := `Bc7RdoCheck

/-- ASTC weight-decimation differential checker (C vectors vs Lean). -/
lean_exe astcdecimcheck where
  root := `AstcDecimCheck

/-- ASTC weight LUT + infill differential checker (C vectors vs Lean). -/
lean_exe astcinfillcheck where
  root := `AstcInfillCheck

/-- ASTC encoder block-mode parse differential checker (C vectors vs Lean). -/
lean_exe astcblockmodecheck where
  root := `AstcBlockModeCheck


/-- ASTC partition-cache differential checker (C vectors vs Lean). -/
lean_exe astcpartitioncheck where
  root := `AstcPartitionCheck

/-- ASTC block-mode candidate list differential checker (C vectors vs Lean). -/
lean_exe astccandidatescheck where
  root := `AstcCandidatesCheck

/-- ASTC endpoint plumbing differential checker (C vectors vs Lean). -/
lean_exe astcendpointscheck where
  root := `AstcEndpointsCheck

/-- ASTC fit-path (projection / weights / fit / misc) differential checker. -/
lean_exe astcfitscheck where
  root := `AstcFitsCheck

/-- ASTC ISE encode bits differential checker. -/
lean_exe astcisecheck where
  root := `AstcIseCheck

/-- ASTC score-from-ideal / score-batch differential checker. -/
lean_exe astcscorecheck where
  root := `AstcScoreCheck

/-- ASTC least-squares / evaluation differential checker. -/
lean_exe astclsqcheck where
  root := `AstcLsqCheck

/-- ASTC partition-search / classification differential checker. -/
lean_exe astcpartselcheck where
  root := `AstcPartselCheck

/-- Tocio op differential checker (C vectors vs Lean kernels). -/
lean_exe tociocheck where
  root := `TocioCheck

/-- LUT-file differential checker (C vectors vs Lean kernels). -/
lean_exe lutcheck where
  root := `LutCheck

/-- SPI file differential checker (C vectors vs Lean parsers). -/
lean_exe spicheck where
  root := `SpiCheck

/-- CLF differential checker (C vectors vs Lean parser). -/
lean_exe clfcheck where
  root := `ClfCheck

/-- CSP differential checker (C vectors vs Lean parser). -/
lean_exe cspcheck where
  root := `CspCheck

/-- Tocio YAML parser differential checker (C vectors vs Lean model). -/
lean_exe yamlcheck where
  root := `YamlCheck

/-- Tocio config-query differential checker (C vectors vs Lean model). -/
lean_exe configcheck where
  root := `ConfigCheck

/-- Tocio processor-build differential checker (C vectors vs Lean model). -/
lean_exe proccheck where
  root := `ProcessorCheck

/-- OpenColorIO built-in transforms: Lean model vs golden values. -/
lean_exe builtincheck where
  root := `BuiltinCheck

/-- Tocio AOT-C codegen differential checker (C vectors vs Lean model). -/
lean_exe codegencheck where
  root := `CodegenCheck

/-- Tocio GLSL codegen differential checker (C vectors vs Lean model). -/
lean_exe glslcheck where
  root := `GLSLCheck

/-- ASTC debug dump (Lean side). -/
lean_exe astcdebug where
  root := `AstcDebug

/-- ASTC LDR block encoder debug driver (decision trace). -/
lean_exe astcldrdbgmain where
  root := `AstcLdrDbgMain

lean_exe aces2gamutcheck where
  root := `Aces2GamutCheck

lean_exe aces2reachsweep where
  root := `Aces2ReachSweep

lean_exe tociowalkbudgetcheck where
  root := `TocioWalkBudgetCheck

lean_exe f64narrowcheck where
  root := `F64NarrowCheck

lean_exe f64exppolycheck where
  root := `F64ExpPolyCheck
