// SPDX-License-Identifier: MIT
#pragma once
#include <FEXCore/Core/CPUID.h>
#include <FEXCore/Core/HostFeatures.h>
#include <FEXCore/Utils/EnumUtils.h>

#include <cstddef>

namespace FEX {
class CPUFeatures {
public:
  class FeatureReg {
  public:
    void SetReg(uint64_t _Reg) {
      Reg = _Reg;
    }

    uint64_t Get() const {
      return Reg;
    }
  protected:
    // All feature flag fields are 4-bits.
    uint64_t GetField(uint64_t Offset) const {
      return (Reg >> Offset) & 0b1111;
    }
    bool GetFlag(uint64_t Offset) const {
      return ((Reg >> Offset) & 1) != 0;
    }
    uint64_t Reg {};
  };

  enum class Feature : uint32_t {
    // ISAR0
    AES,
    PMULL,
    SHA1,
    SHA2,
    SHA512,
    CRC32,
    LSE,
    LSE128,
    RDM,
    SHA3,
    SM3,
    SM4,
    DotProd,
    FlagM,
    FlagM2,
    RNDR,
    // PFR0
    FP,
    FP16,
    ASIMD,
    ASIMD16,
    RAS,
    SVE,
    DIT,
    CSV2,
    CSV3,
    // PFR1
    BTI,
    SSBS,
    SSBS2,
    MTE,
    MTE2,
    MTE3,
    SME,
    SME2,
    // ISAR1
    DPB,
    DPB2,
    JSCVT,
    FCMA,
    LRCPC,
    LRCPC2,
    LRCPC3,
    FRINTTS,
    SB,
    SPECRES,
    SPECRES2,
    BF16,
    EBF16,
    I8MM,
    XS,
    LS64,
    LS64_V,
    LS64_ACCDATA,
    LS64WB,
    // MMFR0
    ECV,
    // MMFR2
    LSE2,
    // ZFR0
    SVE2,
    SVE2_1,
    SVE2_2,
    SVE2_3,
    SVE_AES,
    SVE_PMULL128,
    SVE_AES2,
    SVE_PERM256,
    SVE_BitPerm,
    SVE_BF16,
    SVE_EBF16,
    SVE_B16B16,
    SVE_BFSCALE,
    SVE_B16MM,
    SVE_SHA3,
    SVE_SM4,
    SVE_I8MM,
    SVE_F16F32MM,
    SVE_F32MM,
    SVE_F64MM,
    // SMFR0
    SME_MOP4,
    SME_TMOP,
    SSVE_FEXPA,
    SSVE_AES,
    SSVE_BitPerm,
    SSVE_FP8DOT2,
    SSVE_FP8DOT4,
    SSVE_FP8FMA,
    SME_F8F32,
    SME_F8F16,
    SME_F16F16,
    SME_B16B16,
    SME_F64F64,
    SME_I16I64,
    SME2_0,
    SME2_1,
    SME2_2,
    SME_LUTv2,
    SME_FA64,
    // MMFR1
    AFP,
    // MMFR3
    S1POE,
    // ISAR2
    WFxt,
    RPRES,
    PACQARMA3,
    MOPS,
    HBC,
    CLRBHB,
    SYSREG128,
    SYSINSTR128,
    PRFMSLC,
    PCDPHINT,
    RPRFM,
    CSSC,
    CMPBR,
    LUT,
    // Max indicator
    MAX,
  };

  class DCZIDReg final : public FeatureReg {
  public:
    uint32_t BlockSizeInBytes() const {
      uint32_t DCZID_Log2 = Reg & DCZID_BS_MASK;
      return (1 << DCZID_Log2) * sizeof(uint32_t);
    }

    bool SupportsDCZVA() const {
      return (Reg & DCZID_DZP_MASK) == 0;
    }

    uint32_t TagBlockSizeInBytes() const {
      uint32_t DCZID_Log2T = Reg & DCZID_TBS_MASK;
      return (1 << DCZID_Log2T) * sizeof(uint32_t);
    }

  private:
    // Log2 of the data blocksize in 32-bit words
    [[maybe_unused]] constexpr static uint32_t DCZID_BS_MASK = 0b0000'0'1111;
    // Data Zero Prohibited flag
    // 0b0 = ZVA/GVA/GZVA permitted
    // 0b1 = ZVA/GVA/GZVA prohibited
    [[maybe_unused]] constexpr static uint32_t DCZID_DZP_MASK = 0b0000'1'0000;
    // Log2 of the tag blocksize in 32-bit words
    [[maybe_unused]] constexpr static uint32_t DCZID_TBS_MASK = 0b1111'0'0000;
  };

  // This list is informed by Linux kernel's `Documentation/arch/arm64/cpu-feature-registers.rst`
  enum class FeatureRegType {
    ISAR0_EL1,
    ISAR1_EL1,
    ISAR2_EL1,
    ISAR3_EL1,

    MMFR0_EL1,
    MMFR1_EL1,
    MMFR2_EL1,
    MMFR3_EL1,
    MMFR4_EL1,

    PFR0_EL1,
    PFR1_EL1,
    PFR2_EL1,

    DCZID_EL0,
    ZFR0_EL1,
    SMFR0_EL1,
    FPFR0_EL1,

    MIDR_EL1,
  };

#define FIELD_FETCHER(feature, field, minimum_field) \
  bool Supports##feature() const {                   \
    return GetField(field) >= minimum_field;         \
  }

#define FLAG_FETCHER(feature, flag) \
  bool Supports##feature() const {  \
    return GetFlag(flag);           \
  }

  class ISAR0Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(AES, AES, 0b0001);
    FIELD_FETCHER(PMULL, AES, 0b0010);

    FIELD_FETCHER(SHA1, SHA1, 0b0001);

    FIELD_FETCHER(SHA2, SHA2, 0b0001);
    FIELD_FETCHER(SHA512, SHA2, 0b0010);

    FIELD_FETCHER(CRC32, CRC32, 0b0001);

    FIELD_FETCHER(LSE, Atomic, 0b0010);
    FIELD_FETCHER(LSE128, Atomic, 0b0011);

    FIELD_FETCHER(RDM, RDM, 0b0001);

    FIELD_FETCHER(SHA3, SHA3, 0b0001);

    FIELD_FETCHER(SM3, SM3, 0b0001);

    FIELD_FETCHER(SM4, SM4, 0b0001);

    FIELD_FETCHER(DotProd, DP, 0b0001);

    FIELD_FETCHER(FHM, FHM, 0b0001);
    FIELD_FETCHER(F16F32DOT, FHM, 0b0010);
    FIELD_FETCHER(F16F32MM, FHM, 0b0011);

    FIELD_FETCHER(FlagM, TS, 0b0001);
    FIELD_FETCHER(FlagM2, TS, 0b0010);

    FIELD_FETCHER(TLBIOS, TLB, 0b0001);
    FIELD_FETCHER(TLBIRANGE, TLB, 0b0010);

    FIELD_FETCHER(RNDR, RNDR, 0b0001);

  private:
    enum Field {
      RES0 = 0 * 4,
      AES = 1 * 4,
      SHA1 = 2 * 4,
      SHA2 = 3 * 4,
      CRC32 = 4 * 4,
      Atomic = 5 * 4,
      RES1 = 6 * 4,
      RDM = 7 * 4,
      SHA3 = 8 * 4,
      SM3 = 9 * 4,
      SM4 = 10 * 4,
      DP = 11 * 4,
      FHM = 12 * 4,
      TS = 13 * 4,
      TLB = 14 * 4,
      RNDR = 15 * 4,
    };
  };

  class ISAR1Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(DPB, DPB, 0b0001);
    FIELD_FETCHER(DPB2, DPB, 0b0010);

    // Ignoring APA and API

    FIELD_FETCHER(JSCVT, JSCVT, 0b0001);

    FIELD_FETCHER(FCMA, FCMA, 0b0001);

    FIELD_FETCHER(LRCPC, LRCPC, 0b0001);
    FIELD_FETCHER(LRCPC2, LRCPC, 0b0010);
    FIELD_FETCHER(LRCPC3, LRCPC, 0b0011);
    FIELD_FETCHER(SVE_LRCPC, LRCPC, 0b0100);

    FIELD_FETCHER(PACQARMA5, GPA, 0b0001);

    FIELD_FETCHER(PACIMP, GPI, 0b0001);

    FIELD_FETCHER(FRINTTS, FRINTTS, 0b0001);

    FIELD_FETCHER(SB, SB, 0b0001);

    FIELD_FETCHER(SPECRES, SPECRES, 0b0001);
    FIELD_FETCHER(SPECRES2, SPECRES, 0b0010);

    FIELD_FETCHER(BF16, BF16, 0b0001);
    FIELD_FETCHER(EBF16, BF16, 0b0010);

    FIELD_FETCHER(DGH, DGH, 0b0001);

    FIELD_FETCHER(I8MM, I8MM, 0b0001);

    FIELD_FETCHER(XS, XS, 0b0001);

    FIELD_FETCHER(LS64, LS64, 0b0001);
    FIELD_FETCHER(LS64_V, LS64, 0b0010);
    FIELD_FETCHER(LS64_ACCDATA, LS64, 0b0011);
    FIELD_FETCHER(LS64WB, LS64, 0b0100);

  private:
    enum Field {
      DPB = 0 * 4,
      APA = 1 * 4,
      API = 2 * 4,
      JSCVT = 3 * 4,
      FCMA = 4 * 4,
      LRCPC = 5 * 4,
      GPA = 6 * 4,
      GPI = 7 * 4,
      FRINTTS = 8 * 4,
      SB = 9 * 4,
      SPECRES = 10 * 4,
      BF16 = 11 * 4,
      DGH = 12 * 4,
      I8MM = 13 * 4,
      XS = 14 * 4,
      LS64 = 15 * 4,
    };
  };

  class ISAR2Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(WFxt, WFxt, 0b0010);

    FIELD_FETCHER(RPRES, RPRES, 0b0001);

    FIELD_FETCHER(PACQARMA3, GPA3, 0b0001);

    // Ignoring APA3

    FIELD_FETCHER(MOPS, MOPS, 0b0001);
    FIELD_FETCHER(MOPS_GO, MOPS, 0b0010);

    FIELD_FETCHER(HBC, BC, 0b0001);

    uint64_t PAC_Minor() const {
      return GetField(PAC_frac);
    }

    FIELD_FETCHER(CLRBHB, CLRBHB, 0b0001);

    FIELD_FETCHER(SYSREG128, SYSREG_128, 0b0001);

    FIELD_FETCHER(SYSINSTR128, SYSINSTR_128, 0b0001);

    FIELD_FETCHER(PRFMSLC, PRFMSLC, 0b0001);

    FIELD_FETCHER(PCDPHINT, PCDPHINT, 0b0001);

    FIELD_FETCHER(RPRFM, RPRFM, 0b0001);

    FIELD_FETCHER(CSSC, CSSC, 0b0001);
    FIELD_FETCHER(CMPBR, CSSC, 0b0010);

    FIELD_FETCHER(LUT, LUT, 0b0001);
    FIELD_FETCHER(SVE_LUT6, LUT, 0b0010);

    // Ignoring ATS1A

  private:
    enum Field {
      WFxt = 0 * 4,
      RPRES = 1 * 4,
      GPA3 = 2 * 4,
      APA3 = 3 * 4,
      MOPS = 4 * 4,
      BC = 5 * 4,
      PAC_frac = 6 * 4,
      CLRBHB = 7 * 4,
      SYSREG_128 = 8 * 4,
      SYSINSTR_128 = 9 * 4,
      PRFMSLC = 10 * 4,
      PCDPHINT = 11 * 4,
      RPRFM = 12 * 4,
      CSSC = 13 * 4,
      LUT = 14 * 4,
      ATS1A = 15 * 4,
    };
  };

  class ISAR3Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(CPA, CPA, 0b0001);
    FIELD_FETCHER(CPA2, CPA, 0b0010);

    FIELD_FETCHER(FAMINMAX, FAMINMAX, 0b0001);

    FIELD_FETCHER(TLBIW, TLBIW, 0b0001);

    FIELD_FETCHER(PACM, PACM, 0b0001);
    FIELD_FETCHER(PAuth_LR, PACM, 0b0010);

    FIELD_FETCHER(LSFE, LSFE, 0b0001);

    FIELD_FETCHER(OCCMO, OCCMO, 0b0001);

    FIELD_FETCHER(LSUI, LSUI, 0b0001);

    FIELD_FETCHER(FPRCVT, FPRCVT, 0b0001);

    FIELD_FETCHER(PAuth_EnhCtl, PAC_frac2, 0b0001);

    FIELD_FETCHER(MTETC, MTETC, 0b0001);

    FIELD_FETCHER(CMH, LSCSHINT, 0b0001);

    FIELD_FETCHER(LSCP, LSCP, 0b0001);
    FIELD_FETCHER(LSC64B, LSCP, 0b0010);

    FIELD_FETCHER(MTE_GM0, MTEGM0, 0b0001);

    FIELD_FETCHER(CFLT, CFLT, 0b0001);

    FIELD_FETCHER(HINTE, HINTE, 0b0001);

    FIELD_FETCHER(RLCS, RLCS, 0b0001);

  private:
    enum Field {
      CPA = 0 * 4,
      FAMINMAX = 1 * 4,
      TLBIW = 2 * 4,
      PACM = 3 * 4,
      LSFE = 4 * 4,
      OCCMO = 5 * 4,
      LSUI = 6 * 4,
      FPRCVT = 7 * 4,
      PAC_frac2 = 8 * 4,
      MTETC = 9 * 4,
      LSCSHINT = 10 * 4,
      LSCP = 11 * 4,
      MTEGM0 = 12 * 4,
      CFLT = 13 * 4,
      HINTE = 14 * 4,
      RLCS = 15 * 4,
    };
  };

  class MMFR0Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(LPA, PARange, 0b0110);
    FIELD_FETCHER(D128, PARange, 0b0111);

    FIELD_FETCHER(ASID16, ASIDBits, 0b0010);

    FIELD_FETCHER(MixedEnd, BigEnd, 0b0010);

    // Ignoring SNSMem

    FIELD_FETCHER(MixedEndEL0, BigEndEL0, 0b0010);

    // Ignoring TGran{16,64,4}{,_2}

    FIELD_FETCHER(ExS, ExS, 0b0001);

    FIELD_FETCHER(FGT, FGT, 0b0001);
    FIELD_FETCHER(FGT2, FGT, 0b0010);

    FIELD_FETCHER(ECV, ECV, 0b0001);
    FIELD_FETCHER(ECV_POFF, ECV, 0b0010);

  private:
    enum Field {
      PARange = 0 * 4,
      ASIDBits = 1 * 4,
      BigEnd = 2 * 4,
      SNSMem = 3 * 4,
      BigEndEL0 = 4 * 4,
      TGran16 = 5 * 4,
      TGran64 = 6 * 4,
      TGran4 = 7 * 4,
      TGran16_2 = 8 * 4,
      TGran64_2 = 9 * 4,
      TGran4_2 = 10 * 4,
      ExS = 11 * 4,
      RES0 = 12 * 4,
      RES1 = 13 * 4,
      FGT = 14 * 4,
      ECV = 15 * 4,
    };
  };

  class MMFR1Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(HAF, HAFDBS, 0b0001);
    FIELD_FETCHER(HAFDBS, HAFDBS, 0b0010);
    FIELD_FETCHER(HAFT, HAFDBS, 0b0011);
    FIELD_FETCHER(HDBSS, HAFDBS, 0b0100);

    FIELD_FETCHER(VMID16, VMIDBits, 0b0010);

    FIELD_FETCHER(VHE, VH, 0b0001);

    FIELD_FETCHER(HPDS, HPDS, 0b0001);
    FIELD_FETCHER(HPDS2, HPDS, 0b0010);

    FIELD_FETCHER(LOR, LO, 0b0001);

    FIELD_FETCHER(PAN, PAN, 0b0001);
    FIELD_FETCHER(PAN2, PAN, 0b0010);
    FIELD_FETCHER(PAN3, PAN, 0b0011);

    FIELD_FETCHER(SpecSEI, SpecSEI, 0b0001);

    FIELD_FETCHER(XNX, XNX, 0b0001);

    FIELD_FETCHER(TWED, TWED, 0b0001);

    // Original FEAT_ETS (0b0001) was removed.
    FIELD_FETCHER(ETS2, ETS, 0b0010);
    FIELD_FETCHER(ETS3, ETS, 0b0011);
    FIELD_FETCHER(ETS4, PAN, 0b0100);

    FIELD_FETCHER(HCX, HCX, 0b0001);

    FIELD_FETCHER(AFP, AFP, 0b0001);

    FIELD_FETCHER(nTLBPA, nTLBPA, 0b0001);

    FIELD_FETCHER(TIDCP1, TIDCP1, 0b0001);

    FIELD_FETCHER(CMOW, CMOW, 0b0001);

    FIELD_FETCHER(ECBHB, ECBHB, 0b0001);

  private:
    enum Field {
      HAFDBS = 0 * 4,
      VMIDBits = 1 * 4,
      VH = 2 * 4,
      HPDS = 3 * 4,
      LO = 4 * 4,
      PAN = 5 * 4,
      SpecSEI = 6 * 4,
      XNX = 7 * 4,
      TWED = 8 * 4,
      ETS = 9 * 4,
      HCX = 10 * 4,
      AFP = 11 * 4,
      nTLBPA = 12 * 4,
      TIDCP1 = 13 * 4,
      CMOW = 14 * 4,
      ECBHB = 15 * 4,
    };
  };

  class MMFR2Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(TTCNP, CnP, 0b0001);

    FIELD_FETCHER(UAO, UAO, 0b0001);

    FIELD_FETCHER(LSMAOC, LSM, 0b0001);

    FIELD_FETCHER(IESB, IESB, 0b0001);
    FIELD_FETCHER(IESBv1p1, IESB, 0b0010);

    FIELD_FETCHER(LVA, VARange, 0b0001);
    FIELD_FETCHER(LVA3, VARange, 0b0010);

    FIELD_FETCHER(CCIDX, CCIDX, 0b0001);

    FIELD_FETCHER(NV, NV, 0b0001);
    FIELD_FETCHER(NV2, NV, 0b0010);

    FIELD_FETCHER(TTST, ST, 0b0001);

    FIELD_FETCHER(LSE2, AT, 0b0001);

    FIELD_FETCHER(IDST, IDS, 0b0001);
    FIELD_FETCHER(IDTE3, IDS, 0b0010);

    FIELD_FETCHER(S2FWB, FWB, 0b0001);

    FIELD_FETCHER(HCRMAC, HCRMAC, 0b0001);

    FIELD_FETCHER(TTL, TTL, 0b0001);

    FIELD_FETCHER(BBML1, BBM, 0b0001);
    FIELD_FETCHER(BBML2, BBM, 0b0010);
    FIELD_FETCHER(BBML3, BBM, 0b0011);

    FIELD_FETCHER(EVT, EVT, 0b0001);
    FIELD_FETCHER(EVT2, EVT, 0b0010);

    FIELD_FETCHER(E0PD, E0PD, 0b0001);

  private:
    enum Field {
      CnP = 0 * 4,
      UAO = 1 * 4,
      LSM = 2 * 4,
      IESB = 3 * 4,
      VARange = 4 * 4,
      CCIDX = 5 * 4,
      NV = 6 * 4,
      ST = 7 * 4,
      AT = 8 * 4,
      IDS = 9 * 4,
      FWB = 10 * 4,
      HCRMAC = 11 * 4,
      TTL = 12 * 4,
      BBM = 13 * 4,
      EVT = 14 * 4,
      E0PD = 15 * 4,
    };
  };

  class MMFR3Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(TCR2, TCRX, 0b0001);

    FIELD_FETCHER(SCTLR2, SCTLRX, 0b0001);

    FIELD_FETCHER(S1PIE, S1PIE, 0b0001);

    FIELD_FETCHER(S2PIE, S2PIE, 0b0001);

    FIELD_FETCHER(S1POE, S1POE, 0b0001);
    FIELD_FETCHER(S1POE2, S1POE, 0b0010);

    FIELD_FETCHER(S2POE, S2POE, 0b0001);

    FIELD_FETCHER(AIE, AIE, 0b0001);

    FIELD_FETCHER(MEC, MEC, 0b0001);

    // Ignoring D128{,_2}

    // Ignoring {S,A}NERR

    FIELD_FETCHER(CCONT, CCONT, 0b0001);

    // Ignoring {S,A}DERR

    FIELD_FETCHER(Spec_FPACC, Spec_FPACC, 0b0001);

  private:
    enum Field {
      TCRX = 0 * 4,
      SCTLRX = 1 * 4,
      S1PIE = 2 * 4,
      S2PIE = 3 * 4,
      S1POE = 4 * 4,
      S2POE = 5 * 4,
      AIE = 6 * 4,
      MEC = 7 * 4,
      D128 = 8 * 4,
      D128_2 = 9 * 4,
      SNERR = 10 * 4,
      ANERR = 11 * 4,
      CCONT = 12 * 4,
      SDERR = 13 * 4,
      ADERR = 14 * 4,
      Spec_FPACC = 15 * 4,
    };
  };

  class MMFR4Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(PoPS, PoPS, 0b0001);

    // Ignoring EIESB

    FIELD_FETCHER(ASID2, ASID2, 0b0001);

    FIELD_FETCHER(HACDBS, HACDBS, 0b0001);

    FIELD_FETCHER(NV2p1, NV_frac, 0b0010);
    FIELD_FETCHER(NV3, NV_frac, 0b0011);

    bool SupportsE2H0() const {
      return GetField(E2H0) == 0b0000;
    }

    FIELD_FETCHER(RME_GDI, RMEGDI, 0b0001);

    FIELD_FETCHER(EAESR, EAESR, 0b0001);

    FIELD_FETCHER(E3DSE, E3DSE, 0b0001);

    FIELD_FETCHER(TLBID, TLBID, 0b0001);

    FIELD_FETCHER(SRMASK, SRMASK, 0b0001);
    FIELD_FETCHER(SRMASK2, SRMASK, 0b0010);

    FIELD_FETCHER(TPS, TPS, 0b0001);
    FIELD_FETCHER(TPSP, TPS, 0b0010);

    FIELD_FETCHER(TEV, TEV, 0b0001);

    FIELD_FETCHER(SCR2, SCRX, 0b0001);

    FIELD_FETCHER(MTEFGT, MTEFGT, 0b0001);

  private:
    enum Field {
      PoPS = 0 * 4,
      EIESB = 1 * 4,
      ASID2 = 2 * 4,
      HACDBS = 3 * 4,
      FGWTE3 = 4 * 4,
      NV_frac = 5 * 4,
      E2H0 = 6 * 4,
      RMEGDI = 7 * 4,
      EAESR = 8 * 4,
      E3DSE = 9 * 4,
      TLBID = 10 * 4,
      SRMASK = 11 * 4,
      TPS = 12 * 4,
      TEV = 13 * 4,
      SCRX = 14 * 4,
      MTEFGT = 15 * 4,
    };
  };

  class PFR0Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(AA64_EL0, EL0, 0b0001);
    FIELD_FETCHER(AA32_EL0, EL0, 0b0010);

    FIELD_FETCHER(AA64_EL1, EL1, 0b0001);
    FIELD_FETCHER(AA32_EL1, EL1, 0b0010);

    FIELD_FETCHER(AA64_EL2, EL2, 0b0001);
    FIELD_FETCHER(AA32_EL2, EL2, 0b0010);

    FIELD_FETCHER(AA64_EL3, EL3, 0b0001);
    FIELD_FETCHER(AA32_EL3, EL3, 0b0010);

    bool SupportsFP() const {
      return GetField(FP) != 0b1111;
    }
    FIELD_FETCHER(HP, FP, 0b0001);
    FIELD_FETCHER(FPv2, FP, 0b0010);

    bool SupportsAdvSIMD() const {
      return GetField(AdvSIMD) != 0b1111;
    }
    FIELD_FETCHER(ASIMDHP, AdvSIMD, 0b0001);
    FIELD_FETCHER(ASIMDFPv2, AdvSIMD, 0b0010);

    FIELD_FETCHER(GIC4_0, GIC, 0b0001);
    FIELD_FETCHER(GIC4_1, GIC, 0b0011);

    FIELD_FETCHER(RAS, RAS, 0b0001);
    FIELD_FETCHER(RAS1_1, RAS, 0b0010);
    FIELD_FETCHER(RAS2, RAS, 0b0011);

    FIELD_FETCHER(SVE, SVE, 0b0001);

    FIELD_FETCHER(SEL2, SEL2, 0b0001);

    uint64_t MPAM_Major() const {
      return GetField(MPAM);
    }

    FIELD_FETCHER(AMU1, AMU, 0b0001);
    FIELD_FETCHER(AMU1_1, AMU, 0b0010);

    FIELD_FETCHER(DIT, DIT, 0b0001);
    FIELD_FETCHER(FDIT, DIT, 0b0010);

    FIELD_FETCHER(RME, RME, 0b0001);
    FIELD_FETCHER(RME_GPC2, RME, 0b0010);
    FIELD_FETCHER(RME_GPC3, RME, 0b0011);

    FIELD_FETCHER(CSV2, CSV2, 0b0001);
    FIELD_FETCHER(CSV2_2, CSV2, 0b0010);
    FIELD_FETCHER(CSV2_3, CSV2, 0b0011);

    FIELD_FETCHER(CSV3, CSV3, 0b0001);

  private:
    enum Field {
      EL0 = 0 * 4,
      EL1 = 1 * 4,
      EL2 = 2 * 4,
      EL3 = 3 * 4,
      FP = 4 * 4,
      AdvSIMD = 5 * 4,
      GIC = 6 * 4,
      RAS = 7 * 4,
      SVE = 8 * 4,
      SEL2 = 9 * 4,
      MPAM = 10 * 4,
      AMU = 11 * 4,
      DIT = 12 * 4,
      RME = 13 * 4,
      CSV2 = 14 * 4,
      CSV3 = 15 * 4,
    };
  };

  class PFR1Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(BTI, BT, 0b0001);
    FIELD_FETCHER(BTIE, BT, 0b0010);

    FIELD_FETCHER(SSBS, SSBS, 0b0001);
    FIELD_FETCHER(SSBS2, SSBS, 0b0010);

    FIELD_FETCHER(MTE, MTE, 0b0001);
    FIELD_FETCHER(MTE2, MTE, 0b0010);
    FIELD_FETCHER(MTE3, MTE, 0b0011);

    uint64_t RAS_Minor() const {
      return GetField(RAS_frac);
    }
    uint64_t MPAM_Minor() const {
      return GetField(MPAM_frac);
    }

    FIELD_FETCHER(SME, SME, 0b0001);
    FIELD_FETCHER(SME2, SME, 0b0010);

    FIELD_FETCHER(RNDR_trap, RNDR_trap, 0b0001);

    uint64_t CSV2_Minor() const {
      return GetField(CSV2_frac);
    }

    FIELD_FETCHER(NMI, NMI, 0b0001);

    uint64_t MTE_Minor() const {
      return GetField(MTE_frac);
    }

    FIELD_FETCHER(GCS, GCS, 0b0001);

    FIELD_FETCHER(THE, THE, 0b0001);

    FIELD_FETCHER(MTEX, MTEX, 0b0001);

    FIELD_FETCHER(DoubleFault2, DF2, 0b0001);

    FIELD_FETCHER(PFAR, PFAR, 0b0001);

  private:
    enum Field {
      BT = 0 * 4,
      SSBS = 1 * 4,
      MTE = 2 * 4,
      RAS_frac = 3 * 4,
      MPAM_frac = 4 * 4,
      RES0 = 5 * 4,
      SME = 6 * 4,
      RNDR_trap = 7 * 4,
      CSV2_frac = 8 * 4,
      NMI = 9 * 4,
      MTE_frac = 10 * 4,
      GCS = 11 * 4,
      THE = 12 * 4,
      MTEX = 13 * 4,
      DF2 = 14 * 4,
      PFAR = 15 * 4,
    };
  };

  class PFR2Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(MTE_PERM, MTEPERM, 0b0001);

    FIELD_FETCHER(MTE_STORE_ONLY, MTESTOREONLY, 0b0001);

    FIELD_FETCHER(MTE_TAGGED_FAR, MTEFAR, 0b0001);

    FIELD_FETCHER(GICv5, GCIE, 0b0001);

    FIELD_FETCHER(UINJ, UINJ, 0b0001);

    FIELD_FETCHER(MTE_EIRG, MTEEIRG, 0b0001);

    uint64_t FGDT_Width() const {
      uint64_t FGDT_Raw = GetField(FGDT);
      if (FGDT_Raw == 0b0000) {
        return 3ULL; // 3 bit wide index
      } else if (FGDT_Raw == 0b0001) {
        return 4ULL; // 4 bit wide index
      } else if (FGDT_Raw == 0b0010) {
        return 5ULL; // 5 bit wide index
      } else {
        return 0ULL; // invalid value
      }
    }
    uint64_t FGDT_NumRegs() const {
      uint64_t FGDT_Raw = GetField(FGDT);
      if (FGDT_Raw == 0b0000) {
        return 4ULL; // 4 register pairs implemented
      } else if (FGDT_Raw == 0b0001) {
        return 8ULL; // 8 register pairs implemented
      } else if (FGDT_Raw == 0b0010) {
        return 16ULL; // 16 register pairs implemented
      } else {
        return 0ULL; // invalid value
      }
    }

    FIELD_FETCHER(MPAMv2, MPAM2, 0b0001);

    FIELD_FETCHER(FPMR, FPMR, 0b0001);

    FIELD_FETCHER(VMTE, VMTE, 0b0001);
    FIELD_FETCHER(VMTEE, VMTE, 0b0010);

    FIELD_FETCHER(VMTETC, VMTETC, 0b0001);
    // 0b0010 is reserved
    FIELD_FETCHER(VMTETCE, VMTETC, 0b0011);

    FIELD_FETCHER(VMTETCL, VMTETCL, 0b0001);

  private:
    enum Field {
      MTEPERM = 0 * 4,
      MTESTOREONLY = 1 * 4,
      MTEFAR = 2 * 4,
      GCIE = 3 * 4,
      UINJ = 4 * 4,
      MTEEIRG = 5 * 4,
      FGDT = 6 * 4,
      MPAM2 = 7 * 4,
      FPMR = 8 * 4,
      VMTE = 9 * 4,
      VMTETC = 10 * 4,
      VMTETCL = 11 * 4,
      RES0 = 12 * 4,
      RES1 = 13 * 4,
      RES2 = 14 * 4,
      RES3 = 15 * 4,
    };
  };

  class MIDRReg final : public FeatureReg {
  public:
    uint64_t GetRevision() const {
      return GetField(Revision);
    }
    uint64_t GetPartNum() const {
      return (Reg >> 4) & 0xFFF;
    }
    uint64_t GetArchitecture() const {
      return GetField(Architecture);
    }
    uint64_t GetVariant() const {
      return GetField(Variant);
    }
    uint64_t GetImplementer() const {
      return (Reg >> 24) & 0xFFFF;
    }

  private:
    enum Field {
      Revision = 0 * 4,
      // Partnum is 3 fields [15:4]
      Architecture = 4 * 4,
      Variant = 5 * 4,
      // Implementer is 2 fields [31:24]
      // Upper 32-bits is entirely reserved
    };
  };

  class ZFR0Reg final : public FeatureReg {
  public:
    FIELD_FETCHER(SVE2, SVEver, 0b0001);
    FIELD_FETCHER(SVE2_1, SVEver, 0b0010);
    FIELD_FETCHER(SVE2_2, SVEver, 0b0011);
    FIELD_FETCHER(SVE2_3, SVEver, 0b0100);

    FIELD_FETCHER(SVE_AES, AES, 0b0001);
    FIELD_FETCHER(SVE_PMULL128, AES, 0b0010);
    FIELD_FETCHER(SVE_AES2, AES, 0b0011);

    FIELD_FETCHER(SVE_CompactExpand, EltPerm, 0b0001);
    FIELD_FETCHER(SVE_PERM256, EltPerm, 0b0010);

    FIELD_FETCHER(SVE_BitPerm, BitPerm, 0b0001);

    FIELD_FETCHER(SVE_BF16, BF16, 0b0001);
    FIELD_FETCHER(SVE_EBF16, BF16, 0b0010);

    FIELD_FETCHER(SVE_B16B16, B16B16, 0b0001);
    FIELD_FETCHER(SVE_BFSCALE, B16B16, 0b0010);
    FIELD_FETCHER(SVE_B16MM, B16B16, 0b0011);

    FIELD_FETCHER(SVE_SHA3, SHA3, 0b0001);

    FIELD_FETCHER(SVE_SM4, SM4, 0b0001);

    FIELD_FETCHER(SVE_I8MM, I8MM, 0b0001);

    FIELD_FETCHER(SVE_F16F32MM, F16MM, 0b0001);

    FIELD_FETCHER(SVE_F32MM, F32MM, 0b0001);

    FIELD_FETCHER(SVE_F64MM, F64MM, 0b0001);

    bool HasPerm256Insts() const {
      return SupportsSVE_PERM256() || SupportsSVE_F64MM();
    }

  private:
    enum Field {
      SVEver = 0 * 4,
      AES = 1 * 4,
      RES0 = 2 * 4,
      EltPerm = 3 * 4,
      BitPerm = 4 * 4,
      BF16 = 5 * 4,
      B16B16 = 6 * 4,
      RES1 = 7 * 4,
      SHA3 = 8 * 4,
      RES2 = 9 * 4,
      SM4 = 10 * 4,
      I8MM = 11 * 4,
      F16MM = 12 * 4,
      F32MM = 13 * 4,
      F64MM = 14 * 4,
      RES3 = 15 * 4,
    };
  };

  class SMFR0Reg final : public FeatureReg {
  public:
    FLAG_FETCHER(SME_MOP4, SMOP4);
    FLAG_FETCHER(SME_F16F8F16, F16F8F16);
    FLAG_FETCHER(SME_TMOP, STMOP);
    FLAG_FETCHER(SSVE_FEXPA, SFEXPA);
    FLAG_FETCHER(SSVE_AES, AES);
    FLAG_FETCHER(SSVE_BitPerm, SBitPerm);
    FLAG_FETCHER(SSVE_FP8DOT2, SF8DP2);
    FLAG_FETCHER(SSVE_FP8DOT4, SF8DP4);
    FLAG_FETCHER(SSVE_FP8FMA, SF8FMA);
    FLAG_FETCHER(SME_F8F32, F8F32);
    FLAG_FETCHER(SME_F8F16, F8F16);
    FLAG_FETCHER(SME_F16F16, F16F16);
    FLAG_FETCHER(SME_B16B16, B16B16);
    FLAG_FETCHER(SME_F64F64, F64F64);
    FIELD_FETCHER(SME_I16I64, I16I64, 0b1111);
    FIELD_FETCHER(SME, SMEVer, 0b0000);
    FIELD_FETCHER(SME2_0, SMEVer, 0b0001);
    FIELD_FETCHER(SME2_1, SMEVer, 0b0010);
    FIELD_FETCHER(SME2_2, SMEVer, 0b0011);
    FIELD_FETCHER(SME2_3, SMEVer, 0b0100);
    FLAG_FETCHER(SME_LUTv2, LUTv2);
    FLAG_FETCHER(SME_LUT6, LUT6);
    FLAG_FETCHER(SME_FA64, FA64);

  private:
    enum Field {
      SMOP4 = 0,
      F16F8F16 = 10,
      STMOP = 16,
      SFEXPA = 23,
      AES = 24,
      SBitPerm = 25,
      SF8DP2 = 28,
      SF8DP4 = 29,
      SF8FMA = 30,
      F32F32 = 32,
      BI32I32 = 33,
      B16F32 = 34,
      F16F32 = 35,
      I8I32 = 36, // 4-bit field
      F8F32 = 40,
      F8F16 = 41,
      F16F16 = 42,
      B16B16 = 43,
      I16I32 = 44, // 4-bit field
      F64F64 = 48,
      I16I64 = 52, // 4-bit field
      SMEVer = 56, // 4-bit field
      LUTv2 = 60,
      LUT6 = 61,
      FA64 = 63,
    };
  };

  class FPFR0Reg final : public FeatureReg {
  public:
    FLAG_FETCHER(FP8_E5M2, F8E5M2);
    FLAG_FETCHER(FP8_E4M3, F8E4M3);
    FLAG_FETCHER(F16MM, F16MM2);
    FLAG_FETCHER(F8F16MM, F8MM4);
    FLAG_FETCHER(F8F32MM, F8MM8);
    FLAG_FETCHER(FP8DOT2, F8DP2);
    FLAG_FETCHER(FP8DOT4, F8DP4);
    FLAG_FETCHER(FP8FMA, F8FMA);
    FLAG_FETCHER(FP8_CVT, F8CVT);

    bool SupportsFP8() const {
      return SupportsFP8_CVT() && SupportsFP8_E5M2() && SupportsFP8_E4M3();
    }

  private:
    enum Field {
      F8E5M2 = 0,
      F8E4M3 = 1,
      F16MM2 = 15,
      F8MM4 = 26,
      F8MM8 = 27,
      F8DP2 = 28,
      F8DP4 = 29,
      F8FMA = 30,
      F8CVT = 31,
    };
  };

  class SVEVLReg final : public FeatureReg {};

#undef FIELD_FETCHER
#undef FLAG_FETCHER

  ISAR0Reg ISAR0;
  ISAR1Reg ISAR1;
  ISAR2Reg ISAR2;
  ISAR3Reg ISAR3;

  MMFR0Reg MMFR0;
  MMFR1Reg MMFR1;
  MMFR2Reg MMFR2;
  MMFR3Reg MMFR3;
  MMFR4Reg MMFR4;

  PFR0Reg PFR0;
  PFR1Reg PFR1;
  PFR2Reg PFR2;

  DCZIDReg DCZID;
  ZFR0Reg ZFR0;
  SMFR0Reg SMFR0;
  FPFR0Reg FPFR0;

  MIDRReg MIDR;
  SVEVLReg SVEVL;
  uint64_t CTRReg {};

  static_assert(FEXCore::ToUnderlying(Feature::MAX) < 128);
  static_assert((FEXCore::ToUnderlying(Feature::MAX) / (sizeof(uint64_t) * 8)) == 1);

  bool Supports(Feature feat) const {
    const size_t DWordSelect = FEXCore::ToUnderlying(feat) / (sizeof(uint64_t) * 8);
    const size_t BitSelect = FEXCore::ToUnderlying(feat) - (DWordSelect * (sizeof(uint64_t) * 8));
    return (FeatureBits[DWordSelect] >> BitSelect) & 1;
  }

  void RemoveFeature(Feature feat) {
    const size_t DWordSelect = FEXCore::ToUnderlying(feat) / (sizeof(uint64_t) * 8);
    const size_t BitSelect = FEXCore::ToUnderlying(feat) - (DWordSelect * (sizeof(uint64_t) * 8));
    FeatureBits[DWordSelect] &= ~(1ULL << BitSelect);
  }

  const DCZIDReg& GetDCZID() const {
    return DCZID;
  }

  uint64_t GetSVEVectorLengthInBits() const {
    return SVEVL.Get();
  }

  FEXCore::CPUID::ARMFeatureRegisters GetCPUIDFeatureRegisters() const {
    uint64_t CTR = CTRReg;
    // On Windows, CTR_EL0 comes from the registry instead: macOS traps EL0 reads of it
#if defined(ARCHITECTURE_arm64) && !defined(VIXL_SIMULATOR) && !defined(_WIN32)
    __asm volatile("mrs %[ctr], ctr_el0" : [ctr] "=r"(CTR));
#endif

    return {
      .ISAR0 = ISAR0.Get(),
      .ISAR1 = ISAR1.Get(),
      .ISAR2 = ISAR2.Get(),
      .ISAR3 = ISAR3.Get(),

      .MMFR0 = MMFR0.Get(),
      .MMFR1 = MMFR1.Get(),
      .MMFR2 = MMFR2.Get(),
      .MMFR3 = MMFR3.Get(),
      .MMFR4 = MMFR4.Get(),

      .PFR0 = PFR0.Get(),
      .PFR1 = PFR1.Get(),
      .PFR2 = PFR2.Get(),

      .DCZID = DCZID.Get(),
      .ZFR0 = ZFR0.Get(),
      .SMFR0 = SMFR0.Get(),
      .FPFR0 = FPFR0.Get(),

      .CTR = CTR,
    };
  };

protected:
  void FillFeatureFlags();

  uint64_t FeatureBits[(FEXCore::ToUnderlying(Feature::MAX) / (sizeof(uint64_t) * 8)) + 1] {};

  void SetFeature(Feature feat) {
    const size_t DWordSelect = FEXCore::ToUnderlying(feat) / (sizeof(uint64_t) * 8);
    const size_t BitSelect = FEXCore::ToUnderlying(feat) - (DWordSelect * (sizeof(uint64_t) * 8));
    FeatureBits[DWordSelect] |= 1ULL << BitSelect;
  }
};

void FillMIDRInformationViaLinux(FEXCore::HostFeatures* Features);

void FetchHostFeatures(FEX::CPUFeatures& Features, FEXCore::HostFeatures& HostFeatures, bool SupportsCacheMaintenanceOps, uint64_t CTR,
                       uint64_t MIDR);
FEXCore::HostFeatures FetchHostFeatures(bool Is64BitMode);

// Fetches host CPU features with correct source.
// - If `CPUFeatureRegisters` config is set, use that.
// - If vixl simulator is used, everything minus what it doesn't support.
// - Otherwise read EL1 identification registers through `GetCPUFeaturesFromIDRegisters()`
FEX::CPUFeatures FetchCPUFeatures();

// Fetches host CPU features only through the EL1 identification registers.
FEX::CPUFeatures GetCPUFeaturesFromIDRegisters();
} // namespace FEX
