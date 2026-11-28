// Generated from CommonLibF4's ENUM_FORM_ID (same values on Old-Gen, Next-Gen and Anniversary).
#pragma once

namespace probe
{
	inline constexpr const char* kFormTypeNames[] = {
		"NONE", "TES4", "GRUP", "GMST", "KYWD", "LCRT", "AACT", "TRNS",
		"CMPO", "TXST", "MICN", "GLOB", "DMGT", "CLAS", "FACT", "HDPT",
		"EYES", "RACE", "SOUN", "ASPC", "SKIL", "MGEF", "SCPT", "LTEX",
		"ENCH", "SPEL", "SCRL", "ACTI", "TACT", "ARMO", "BOOK", "CONT",
		"DOOR", "INGR", "LIGH", "MISC", "STAT", "SCOL", "MSTT", "GRAS",
		"TREE", "FLOR", "FURN", "WEAP", "AMMO", "NPC_", "LVLN", "KEYM",
		"ALCH", "IDLM", "NOTE", "PROJ", "HAZD", "BNDS", "SLGM", "TERM",
		"LVLI", "WTHR", "CLMT", "SPGD", "RFCT", "REGN", "NAVI", "CELL",
		"REFR", "ACHR", "PMIS", "PARW", "PGRE", "PBEA", "PFLA", "PCON",
		"PBAR", "PHZD", "WRLD", "LAND", "NAVM", "TLOD", "DIAL", "INFO",
		"QUST", "IDLE", "PACK", "CSTY", "LSCR", "LVSP", "ANIO", "WATR",
		"EFSH", "TOFT", "EXPL", "DEBR", "IMGS", "IMAD", "FLST", "PERK",
		"BPTD", "ADDN", "AVIF", "CAMS", "CPTH", "VTYP", "MATT", "IPCT",
		"IPDS", "ARMA", "ECZN", "LCTN", "MESG", "RGDL", "DOBJ", "DFOB",
		"LGTM", "MUSC", "FSTP", "FSTS", "SMBN", "SMQN", "SMEN", "DLBR",
		"MUST", "DLVW", "WOOP", "SHOU", "EQUP", "RELA", "SCEN", "ASTP",
		"OTFT", "ARTO", "MATO", "MOVT", "SNDR", "DUAL", "SNCT", "SOPM",
		"COLL", "CLFM", "REVB", "PKIN", "RFGP", "AMDL", "LAYR", "COBJ",
		"OMOD", "MSWP", "ZOOM", "INNR", "KSSM", "AECH", "SCCO", "AORU",
		"SCSN", "STAG", "NOCM", "LENS", "LSPR", "GDRY", "OVIS",
	};

	inline const char* FormTypeName(unsigned a_type)
	{
		return a_type < sizeof(kFormTypeNames) / sizeof(kFormTypeNames[0]) ? kFormTypeNames[a_type] : "????";
	}
}
