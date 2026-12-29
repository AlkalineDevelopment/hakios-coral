// SPDX-License-Identifier: APSL-2.0
// Test reference only. The lines below the marker are an unchanged copy from
// HakiOS common af2c28996adea7dabcc63fe323a8170e1e8b9dd3,
// arch/arm64/tools/pacstrip.c. tests/test_rewrite.py compares them with a
// local checkout. See NOTICE.md.
#define NOP 0xd503201fu
// ---- copy ----
/* ---- instruction classes ---- */

enum {
	R_RETA, R_BRA, R_BLRA, R_BRAZ, R_BLRAZ, R_PACAUT, R_XPAC, R_PACGA,
	R_LDRA_LDR, R_LDRA_LDUR, R_LDRA_PRE, R_LDAPUR0, R_STLUR0,
	NREW
};
static const char *const rew_name[NREW] = {
	"RETAA/RETAB -> RET",
	"BRAA/BRAB -> BR",
	"BLRAA/BLRAB -> BLR",
	"BRAAZ/BRABZ -> BR",
	"BLRAAZ/BLRABZ -> BLR",
	"PAC*/AUT* register forms -> NOP",
	"XPACI/XPACD -> NOP",
	"PACGA -> EOR",
	"LDRAA/LDRAB #off>=0 -> LDR (imm12)",
	"LDRAA/LDRAB #-256..-8 -> LDUR",
	"LDRAA/LDRAB ! #-256..248 -> LDR pre-index",
	"LDAPUR{B,H,W,X} #0 -> LDAPR",
	"STLUR{B,H,W,X} #0 -> STLR",
};

/* left over: what such a CPU cannot execute and pacstrip cannot rewrite */
struct lclass {
	const char *name;
	uint32_t mask, value; /* 0, 0: decided in classify() */
};
enum { L_LDRA_NOWB, L_LDRA_WB, L_RCPC2_OFF, L_LDAPURS, L_TABLE };
static const struct lclass left_class[] = {
	{ "LDRAA/LDRAB #-4096..-264 (no LDR form)", 0, 0 },
	{ "LDRAA/LDRAB ! #off outside -256..248",   0, 0 },
	{ "LDAPUR/STLUR #off != 0 (RCPC2)",         0, 0 },
	{ "LDAPURS* sign-extending (RCPC2)",        0, 0 },
	{ "ERETAA/ERETAB",                 0xfffffbff, 0xd69f0bff },
	{ "FJCVTZS (JSCVT)",               0xfffffc00, 0x1e7e0000 },
	{ "FMLAL/FMLSL vector (FHM)",      0xbf60fc00, 0x0e20ec00 },
	{ "FMLAL2/FMLSL2 vector (FHM)",    0xbf60fc00, 0x2e20cc00 },
	{ "FMLAL/FMLSL by element (FHM)",  0xbfc0b400, 0x0f800000 },
	{ "FMLAL2/FMLSL2 by element (FHM)", 0xbfc0b400, 0x2f808000 },
	{ "FCMLA vector (FCMA)",           0xbf20e400, 0x2e00c400 },
	{ "FCADD (FCMA)",                  0xbf20ec00, 0x2e00e400 },
	{ "FCMLA by element (FCMA)",       0xbf009400, 0x2f001000 },
	{ "CFINV/XAFLAG/AXFLAG (FlagM)",   0xffffff9f, 0xd500401f },
	{ "RMIF (FlagM)",                  0xffe07c10, 0xba000400 },
	{ "SETF8/SETF16 (FlagM)",          0xffffbc1f, 0x3a00080d },
	{ "SB",                            0xffffffff, 0xd50330ff },
	{ "EOR3/BCAX (SHA3)",              0xffc08000, 0xce000000 },
	{ "RAX1/SHA512H/H2/SU1",           0xffe0f000, 0xce608000 },
	{ "SHA512SU0/SM4E",                0xfffff800, 0xcec08000 },
	{ "XAR (SHA3)",                    0xffe00000, 0xce800000 },
	{ "SM3SS1/SM3TT* (SM3)",           0xffe00000, 0xce400000 },
	{ "SM3PARTW1/2, SM4EKEY",          0xffe0f000, 0xce60c000 },
	{ "FRINT32/64 scalar (FRINTTS)",   0xffbe7c00, 0x1e284000 },
	{ "DC CVADP",                      0xffffffe0, 0xd50b7d20 },
	{ "SMMLA (I8MM)",                  0xffe0fc00, 0x4e80a400 },
	{ "Apple AMX",                     0xfffffc00, 0x00201000 },
};
#define NLEFT ((int)(sizeof(left_class) / sizeof(left_class[0])))

/* classify() results: 0..NREW-1 rewritable, LEFT0+i left over i, C_HINT kept, C_NONE nothing */
#define LEFT0  64
#define C_HINT 128
#define C_NONE (-1)

static int
classify(uint32_t x, uint32_t *out)
{
	uint32_t base = x & 0x3ffu; /* Rn:Rt (Rn at 9..5, Rt/Rd at 4..0) */
	uint32_t rn = (x >> 5) & 31;

	if ((x & 0xfffffbffu) == 0xd65f0bffu) {
		*out = 0xd65f03c0u;
		return R_RETA;
	}
	if ((x & 0xfffff800u) == 0xd71f0800u) {
		*out = 0xd61f0000u | rn << 5;
		return R_BRA;
	}
	if ((x & 0xfffff800u) == 0xd73f0800u) {
		*out = 0xd63f0000u | rn << 5;
		return R_BLRA;
	}
	if ((x & 0xfffff81fu) == 0xd61f081fu) {
		*out = 0xd61f0000u | rn << 5;
		return R_BRAZ;
	}
	if ((x & 0xfffff81fu) == 0xd63f081fu) {
		*out = 0xd63f0000u | rn << 5;
		return R_BLRAZ;
	}
	if ((x & 0xffffc000u) == 0xdac10000u) {
		/* opcode 0..7: PACIA..AUTDB Xd, Xn|SP; 8..15: PACIZA..AUTDZB Xd (Rn must be 11111) */
		if (((x >> 10) & 15) < 8 || rn == 31) {
			*out = NOP;
			return R_PACAUT;
		}
		return C_NONE;
	}
	if ((x & 0xfffffbe0u) == 0xdac143e0u) {
		*out = NOP;
		return R_XPAC;
	}
	if ((x & 0xffe0fc00u) == 0x9ac03000u) {
		*out = 0xca000000u | (x & 0x001f03ffu);
		return R_PACGA;
	}
	if ((x & 0xff200400u) == 0xf8200400u) {
		/* LDRAA/LDRAB: M at 23, S at 22, imm9 at 20..12, W at 11; offset = SExt(S:imm9) * 8 */
		int32_t imm = (int32_t)(((x >> 12) & 0x1ff) | ((x >> 22) & 1) << 9);
		int32_t off;

		if (imm & 0x200)
			imm -= 0x400;
		off = imm * 8;
		if (!(x & (1u << 11))) {
			if (off >= 0) {
				*out = 0xf9400000u | (uint32_t)(off / 8) << 10 | base;
				return R_LDRA_LDR;
			}
			if (off >= -256) {
				*out = 0xf8400000u | ((uint32_t)off & 0x1ff) << 12 | base;
				return R_LDRA_LDUR;
			}
			return LEFT0 + L_LDRA_NOWB;
		}
		if (off >= -256 && off <= 255) {
			*out = 0xf8400c00u | ((uint32_t)off & 0x1ff) << 12 | base;
			return R_LDRA_PRE;
		}
		return LEFT0 + L_LDRA_WB;
	}
	if ((x & 0x3f200c00u) == 0x19000000u) {
		/* RCPC2: size at 31..30, opc at 23..22, imm9 at 20..12 */
		uint32_t size = x >> 30, opc = (x >> 22) & 3, imm9 = (x >> 12) & 0x1ff;

		switch (opc) {
		case 0: /* STLURB/STLURH/STLUR W/X */
			if (imm9 != 0)
				return LEFT0 + L_RCPC2_OFF;
			*out = size << 30 | 0x089ffc00u | base;
			return R_STLUR0;
		case 1: /* LDAPURB/LDAPURH/LDAPUR W/X */
			if (imm9 != 0)
				return LEFT0 + L_RCPC2_OFF;
			*out = size << 30 | 0x38bfc000u | base;
			return R_LDAPUR0;
		case 2: /* LDAPURSB/LDAPURSH/LDAPURSW Xt; size 3 unallocated */
			return size < 3 ? LEFT0 + L_LDAPURS : C_NONE;
		default: /* LDAPURSB/LDAPURSH Wt; size 2/3 unallocated */
			return size < 2 ? LEFT0 + L_LDAPURS : C_NONE;
		}
	}
	if ((x & 0xffffff1fu) == 0xd503231fu || (x & 0xffffff1fu) == 0xd503211fu || x == 0xd50320ffu)
		return C_HINT;
	for (int l = L_TABLE; l < NLEFT; l++)
		if ((x & left_class[l].mask) == left_class[l].value)
			return LEFT0 + l;
	return C_NONE;
}

