/* ------------------------------------------------------------
author: "Zrythm"
copyright: "© 2022 Alexandros Theodotou"
license: "AGPL-3.0-or-later"
name: "Zita Rev1"
version: "1.0"
Code generated with Faust 2.95.5 (https://faust.grame.fr)
Compilation options: -a data/plugins/zrythm-arch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn zita_rev1 -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 0
------------------------------------------------------------ */

#ifndef  __zita_rev1_H__
#define  __zita_rev1_H__

/************************************************************************
 IMPORTANT NOTE : this file contains two clearly delimited sections :
 the ARCHITECTURE section (in two parts) and the USER section.
 The ARCHITECTURE section is licensed under the Zrythm license
 (LicenseRef-ZrythmLicense). The USER section is replaced by
 Faust-generated code, whose license follows the corresponding .dsp file.
 *************************************************************************/

/******************* BEGIN ARCHITECTURE SECTION (part 1/2) ****************/

// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense


#include "plugins/faust/faust_base.h"

// The generated code references the base classes unqualified
using zrythm::plugins::faust::Meta;
using zrythm::plugins::faust::dsp;
using zrythm::plugins::faust::Soundfile;
using zrythm::plugins::faust::UI;

/******************** END ARCHITECTURE SECTION (part 1/2) *****************/

/************************** BEGIN USER SECTION ****************************/

#ifndef FAUSTFLOAT
#define FAUSTFLOAT float
#endif 

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <math.h>
#ifndef FAUST_INT_WRAP
#define FAUST_INT_WRAP
inline int faust_wrap_add(int a, int b) { return int((unsigned int)a + (unsigned int)b); }
inline int faust_wrap_sub(int a, int b) { return int((unsigned int)a - (unsigned int)b); }
inline int faust_wrap_mul(int a, int b) { return int((unsigned int)a * (unsigned int)b); }
#endif


#ifndef FAUSTCLASS 
#define FAUSTCLASS zita_rev1
#endif

#ifdef __APPLE__ 
#define exp10f __exp10f
#define exp10 __exp10
#endif

#if defined(_WIN32)
#define RESTRICT __restrict
#else
#define RESTRICT __restrict__
#endif

static float zita_rev1_faustpower2_f(float value_f) {
	return value_f * value_f;
}

class zita_rev1 : public dsp {
	
 private:
	
	FAUSTFLOAT fHslider0;
	int IOTA0;
	float fVec0[16384];
	FAUSTFLOAT fHslider1;
	int fSampleRate;
	float fConst0;
	float fConst1;
	FAUSTFLOAT fHslider2;
	float fRec0[2];
	float fConst2;
	float fConst3;
	FAUSTFLOAT fHslider3;
	float fConst4;
	float fConst5;
	FAUSTFLOAT fHslider4;
	float fVec1[2];
	float fRec2[2];
	float fConst6;
	FAUSTFLOAT fHslider5;
	float fVec2[32768];
	float fConst7;
	int iConst8;
	float fVec3[4096];
	int iConst9;
	float fRec3[2];
	float fRec5[2];
	float fConst10;
	float fConst11;
	float fVec4[2];
	float fRec7[2];
	float fVec5[16384];
	float fVec6[65536];
	float fConst12;
	int iConst13;
	float fVec7[8192];
	int iConst14;
	float fRec8[2];
	float fRec10[2];
	float fConst15;
	float fConst16;
	float fVec8[2];
	float fRec12[2];
	float fVec9[32768];
	float fConst17;
	int iConst18;
	float fVec10[8192];
	int iConst19;
	float fRec13[2];
	float fRec15[2];
	float fConst20;
	float fConst21;
	float fVec11[2];
	float fRec17[2];
	float fVec12[32768];
	float fConst22;
	int iConst23;
	float fVec13[4096];
	int iConst24;
	float fRec18[2];
	float fRec20[2];
	float fConst25;
	float fConst26;
	float fVec14[2];
	float fRec22[2];
	float fVec15[65536];
	float fConst27;
	int iConst28;
	float fVec16[8192];
	int iConst29;
	float fRec23[2];
	float fRec25[2];
	float fConst30;
	float fConst31;
	float fVec17[2];
	float fRec27[2];
	float fVec18[65536];
	float fConst32;
	int iConst33;
	float fVec19[8192];
	int iConst34;
	float fRec28[2];
	float fRec30[2];
	float fConst35;
	float fConst36;
	float fVec20[2];
	float fRec32[2];
	float fVec21[65536];
	float fConst37;
	int iConst38;
	float fVec22[8192];
	int iConst39;
	float fRec33[2];
	float fRec35[2];
	float fConst40;
	float fConst41;
	float fVec23[2];
	float fRec37[2];
	float fVec24[65536];
	float fConst42;
	int iConst43;
	float fVec25[4096];
	int iConst44;
	float fRec38[2];
	float fRec40[2];
	float fRec41[2];
	float fRec42[2];
	float fRec43[2];
	float fRec44[2];
	float fRec45[2];
	float fRec46[2];
	float fRec47[2];
	
 public:
	zita_rev1() {
	}
	
	zita_rev1(const zita_rev1&) = default;
	
	virtual ~zita_rev1() = default;
	
	zita_rev1& operator=(const zita_rev1&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Zrythm");
		m->declare("basics.lib/name", "Faust Basic Element Library");
		m->declare("basics.lib/version", "1.23.10");
		m->declare("compile_options", "-a data/plugins/zrythm-arch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn zita_rev1 -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 0");
		m->declare("copyright", "© 2022 Alexandros Theodotou");
		m->declare("delays.lib/name", "Faust Delay Library");
		m->declare("delays.lib/version", "1.3.4");
		m->declare("description", "Zita reverb algorithm");
		m->declare("filename", "zita_rev1.dsp");
		m->declare("filters.lib/_tanhalf:author", "Julius O. Smith III");
		m->declare("filters.lib/_tanhalf:license", "MIT");
		m->declare("filters.lib/allpass_comb:author", "Julius O. Smith III");
		m->declare("filters.lib/allpass_comb:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/allpass_comb:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/lowpass0_highpass1:author", "Julius O. Smith III");
		m->declare("filters.lib/lowpass0_highpass1:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/lowpass0_highpass1:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/lowpass:author", "Julius O. Smith III");
		m->declare("filters.lib/lowpass:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/lowpass:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/name", "Faust Filters Library");
		m->declare("filters.lib/tf1s:author", "Julius O. Smith III");
		m->declare("filters.lib/tf1s:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/tf1s:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/version", "1.13.7");
		m->declare("license", "AGPL-3.0-or-later");
		m->declare("maths.lib/author", "GRAME");
		m->declare("maths.lib/copyright", "GRAME");
		m->declare("maths.lib/license", "LicenseRef-LGPL-2.1-or-later-with-Faust-exception");
		m->declare("maths.lib/name", "Faust Math Library");
		m->declare("maths.lib/version", "2.9.6");
		m->declare("name", "Zita Rev1");
		m->declare("platform.lib/name", "Generic Platform Library");
		m->declare("platform.lib/version", "1.3.2");
		m->declare("reverbs.lib/name", "Faust Reverb Library");
		m->declare("reverbs.lib/version", "1.6.2");
		m->declare("routes.lib/hadamard:author", "Remy Muller, revised by Romain Michon");
		m->declare("routes.lib/name", "Faust Signal Routing Library");
		m->declare("routes.lib/version", "1.4.1");
		m->declare("signals.lib/name", "Faust Routing Library");
		m->declare("signals.lib/version", "1.8.3");
		m->declare("version", "1.0");
		m->declare("zrythm-utils.lib/copyright", "© 2022 Alexandros Theodotou");
		m->declare("zrythm-utils.lib/license", "AGPL-3.0-or-later");
		m->declare("zrythm-utils.lib/name", "Zrythm utils");
		m->declare("zrythm-utils.lib/version", "1.0");
	}

	virtual int getNumInputs() {
		return 2;
	}
	virtual int getNumOutputs() {
		return 2;
	}
	
	static void classInit(int) {
	}
	
	virtual void instanceConstants(int sample_rate) {
		fSampleRate = sample_rate;
		fConst0 = std::min<float>(1.92e+05f, std::max<float>(5e+01f, static_cast<float>(fSampleRate)));
		fConst1 = 3.1415927f / fConst0;
		fConst2 = std::floor(0.153129f * fConst0 + 0.5f);
		fConst3 = 6.9077554f * (fConst2 / fConst0);
		fConst4 = 0.49f * fConst0;
		fConst5 = 6.2831855f / fConst0;
		fConst6 = 0.001f * fConst0;
		fConst7 = std::floor(0.020346f * fConst0 + 0.5f);
		iConst8 = static_cast<int>(std::min<float>(32768.0f, std::max<float>(0.0f, fConst2 + (-1.0f - fConst7))));
		iConst9 = static_cast<int>(std::min<float>(4096.0f, std::max<float>(0.0f, fConst7 + -1.0f)));
		fConst10 = std::floor(0.174713f * fConst0 + 0.5f);
		fConst11 = 6.9077554f * (fConst10 / fConst0);
		fConst12 = std::floor(0.022904f * fConst0 + 0.5f);
		iConst13 = static_cast<int>(std::min<float>(32768.0f, std::max<float>(0.0f, fConst10 + (-1.0f - fConst12))));
		iConst14 = static_cast<int>(std::min<float>(8192.0f, std::max<float>(0.0f, fConst12 + -1.0f)));
		fConst15 = std::floor(0.127837f * fConst0 + 0.5f);
		fConst16 = 6.9077554f * (fConst15 / fConst0);
		fConst17 = std::floor(0.031604f * fConst0 + 0.5f);
		iConst18 = static_cast<int>(std::min<float>(32768.0f, std::max<float>(0.0f, fConst15 + (-1.0f - fConst17))));
		iConst19 = static_cast<int>(std::min<float>(8192.0f, std::max<float>(0.0f, fConst17 + -1.0f)));
		fConst20 = std::floor(0.125f * fConst0 + 0.5f);
		fConst21 = 6.9077554f * (fConst20 / fConst0);
		fConst22 = std::floor(0.013458f * fConst0 + 0.5f);
		iConst23 = static_cast<int>(std::min<float>(32768.0f, std::max<float>(0.0f, fConst20 + (-1.0f - fConst22))));
		iConst24 = static_cast<int>(std::min<float>(4096.0f, std::max<float>(0.0f, fConst22 + -1.0f)));
		fConst25 = std::floor(0.210389f * fConst0 + 0.5f);
		fConst26 = 6.9077554f * (fConst25 / fConst0);
		fConst27 = std::floor(0.024421f * fConst0 + 0.5f);
		iConst28 = static_cast<int>(std::min<float>(65536.0f, std::max<float>(0.0f, fConst25 + (-1.0f - fConst27))));
		iConst29 = static_cast<int>(std::min<float>(8192.0f, std::max<float>(0.0f, fConst27 + -1.0f)));
		fConst30 = std::floor(0.192303f * fConst0 + 0.5f);
		fConst31 = 6.9077554f * (fConst30 / fConst0);
		fConst32 = std::floor(0.029291f * fConst0 + 0.5f);
		iConst33 = static_cast<int>(std::min<float>(32768.0f, std::max<float>(0.0f, fConst30 + (-1.0f - fConst32))));
		iConst34 = static_cast<int>(std::min<float>(8192.0f, std::max<float>(0.0f, fConst32 + -1.0f)));
		fConst35 = std::floor(0.256891f * fConst0 + 0.5f);
		fConst36 = 6.9077554f * (fConst35 / fConst0);
		fConst37 = std::floor(0.027333f * fConst0 + 0.5f);
		iConst38 = static_cast<int>(std::min<float>(65536.0f, std::max<float>(0.0f, fConst35 + (-1.0f - fConst37))));
		iConst39 = static_cast<int>(std::min<float>(8192.0f, std::max<float>(0.0f, fConst37 + -1.0f)));
		fConst40 = std::floor(0.219991f * fConst0 + 0.5f);
		fConst41 = 6.9077554f * (fConst40 / fConst0);
		fConst42 = std::floor(0.019123f * fConst0 + 0.5f);
		iConst43 = static_cast<int>(std::min<float>(65536.0f, std::max<float>(0.0f, fConst40 + (-1.0f - fConst42))));
		iConst44 = static_cast<int>(std::min<float>(4096.0f, std::max<float>(0.0f, fConst42 + -1.0f)));
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(5e+01f);
		fHslider1 = static_cast<FAUSTFLOAT>(2.0f);
		fHslider2 = static_cast<FAUSTFLOAT>(2e+02f);
		fHslider3 = static_cast<FAUSTFLOAT>(6e+03f);
		fHslider4 = static_cast<FAUSTFLOAT>(3.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(2e+01f);
	}
	
	virtual void instanceClear() {
		IOTA0 = 0;
		for (int l0 = 0; l0 < 16384; l0 = faust_wrap_add(l0, 1)) {
			fVec0[l0] = 0.0f;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fRec0[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			fVec1[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fRec2[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 32768; l4 = faust_wrap_add(l4, 1)) {
			fVec2[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 4096; l5 = faust_wrap_add(l5, 1)) {
			fVec3[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			fRec3[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 2; l7 = faust_wrap_add(l7, 1)) {
			fRec5[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 2; l8 = faust_wrap_add(l8, 1)) {
			fVec4[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 2; l9 = faust_wrap_add(l9, 1)) {
			fRec7[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 16384; l10 = faust_wrap_add(l10, 1)) {
			fVec5[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 65536; l11 = faust_wrap_add(l11, 1)) {
			fVec6[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 8192; l12 = faust_wrap_add(l12, 1)) {
			fVec7[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec8[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fRec10[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fVec8[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec12[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 32768; l17 = faust_wrap_add(l17, 1)) {
			fVec9[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 8192; l18 = faust_wrap_add(l18, 1)) {
			fVec10[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			fRec13[l19] = 0.0f;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			fRec15[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fVec11[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec17[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 32768; l23 = faust_wrap_add(l23, 1)) {
			fVec12[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 4096; l24 = faust_wrap_add(l24, 1)) {
			fVec13[l24] = 0.0f;
		}
		for (int l25 = 0; l25 < 2; l25 = faust_wrap_add(l25, 1)) {
			fRec18[l25] = 0.0f;
		}
		for (int l26 = 0; l26 < 2; l26 = faust_wrap_add(l26, 1)) {
			fRec20[l26] = 0.0f;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			fVec14[l27] = 0.0f;
		}
		for (int l28 = 0; l28 < 2; l28 = faust_wrap_add(l28, 1)) {
			fRec22[l28] = 0.0f;
		}
		for (int l29 = 0; l29 < 65536; l29 = faust_wrap_add(l29, 1)) {
			fVec15[l29] = 0.0f;
		}
		for (int l30 = 0; l30 < 8192; l30 = faust_wrap_add(l30, 1)) {
			fVec16[l30] = 0.0f;
		}
		for (int l31 = 0; l31 < 2; l31 = faust_wrap_add(l31, 1)) {
			fRec23[l31] = 0.0f;
		}
		for (int l32 = 0; l32 < 2; l32 = faust_wrap_add(l32, 1)) {
			fRec25[l32] = 0.0f;
		}
		for (int l33 = 0; l33 < 2; l33 = faust_wrap_add(l33, 1)) {
			fVec17[l33] = 0.0f;
		}
		for (int l34 = 0; l34 < 2; l34 = faust_wrap_add(l34, 1)) {
			fRec27[l34] = 0.0f;
		}
		for (int l35 = 0; l35 < 65536; l35 = faust_wrap_add(l35, 1)) {
			fVec18[l35] = 0.0f;
		}
		for (int l36 = 0; l36 < 8192; l36 = faust_wrap_add(l36, 1)) {
			fVec19[l36] = 0.0f;
		}
		for (int l37 = 0; l37 < 2; l37 = faust_wrap_add(l37, 1)) {
			fRec28[l37] = 0.0f;
		}
		for (int l38 = 0; l38 < 2; l38 = faust_wrap_add(l38, 1)) {
			fRec30[l38] = 0.0f;
		}
		for (int l39 = 0; l39 < 2; l39 = faust_wrap_add(l39, 1)) {
			fVec20[l39] = 0.0f;
		}
		for (int l40 = 0; l40 < 2; l40 = faust_wrap_add(l40, 1)) {
			fRec32[l40] = 0.0f;
		}
		for (int l41 = 0; l41 < 65536; l41 = faust_wrap_add(l41, 1)) {
			fVec21[l41] = 0.0f;
		}
		for (int l42 = 0; l42 < 8192; l42 = faust_wrap_add(l42, 1)) {
			fVec22[l42] = 0.0f;
		}
		for (int l43 = 0; l43 < 2; l43 = faust_wrap_add(l43, 1)) {
			fRec33[l43] = 0.0f;
		}
		for (int l44 = 0; l44 < 2; l44 = faust_wrap_add(l44, 1)) {
			fRec35[l44] = 0.0f;
		}
		for (int l45 = 0; l45 < 2; l45 = faust_wrap_add(l45, 1)) {
			fVec23[l45] = 0.0f;
		}
		for (int l46 = 0; l46 < 2; l46 = faust_wrap_add(l46, 1)) {
			fRec37[l46] = 0.0f;
		}
		for (int l47 = 0; l47 < 65536; l47 = faust_wrap_add(l47, 1)) {
			fVec24[l47] = 0.0f;
		}
		for (int l48 = 0; l48 < 4096; l48 = faust_wrap_add(l48, 1)) {
			fVec25[l48] = 0.0f;
		}
		for (int l49 = 0; l49 < 2; l49 = faust_wrap_add(l49, 1)) {
			fRec38[l49] = 0.0f;
		}
		for (int l50 = 0; l50 < 2; l50 = faust_wrap_add(l50, 1)) {
			fRec40[l50] = 0.0f;
		}
		for (int l51 = 0; l51 < 2; l51 = faust_wrap_add(l51, 1)) {
			fRec41[l51] = 0.0f;
		}
		for (int l52 = 0; l52 < 2; l52 = faust_wrap_add(l52, 1)) {
			fRec42[l52] = 0.0f;
		}
		for (int l53 = 0; l53 < 2; l53 = faust_wrap_add(l53, 1)) {
			fRec43[l53] = 0.0f;
		}
		for (int l54 = 0; l54 < 2; l54 = faust_wrap_add(l54, 1)) {
			fRec44[l54] = 0.0f;
		}
		for (int l55 = 0; l55 < 2; l55 = faust_wrap_add(l55, 1)) {
			fRec45[l55] = 0.0f;
		}
		for (int l56 = 0; l56 < 2; l56 = faust_wrap_add(l56, 1)) {
			fRec46[l56] = 0.0f;
		}
		for (int l57 = 0; l57 < 2; l57 = faust_wrap_add(l57, 1)) {
			fRec47[l57] = 0.0f;
		}
	}
	
	virtual void init(int sample_rate) {
		classInit(sample_rate);
		instanceInit(sample_rate);
	}
	
	virtual void instanceInit(int sample_rate) {
		instanceConstants(sample_rate);
		instanceResetUserInterface();
		instanceClear();
	}
	
	virtual zita_rev1* clone() {
		return new zita_rev1(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Zita Rev1");
		ui_interface->declare(&fHslider5, "1", "");
		ui_interface->declare(&fHslider5, "unit", "ms");
		ui_interface->addHorizontalSlider("Pre-Delay", &fHslider5, FAUSTFLOAT(2e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1e+02f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider2, "2", "");
		ui_interface->declare(&fHslider2, "unit", "Hz");
		ui_interface->addHorizontalSlider("F1", &fHslider2, FAUSTFLOAT(2e+02f), FAUSTFLOAT(5e+01f), FAUSTFLOAT(1e+03f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider3, "3", "");
		ui_interface->declare(&fHslider3, "unit", "Hz");
		ui_interface->addHorizontalSlider("F2", &fHslider3, FAUSTFLOAT(6e+03f), FAUSTFLOAT(1.5e+03f), FAUSTFLOAT(9.408e+04f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider4, "4", "");
		ui_interface->declare(&fHslider4, "tooltip", "T60 = time (in seconds) to decay 60dB in low-frequency band");
		ui_interface->declare(&fHslider4, "unit", "s");
		ui_interface->addHorizontalSlider("Low RT60", &fHslider4, FAUSTFLOAT(3.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(8.0f), FAUSTFLOAT(0.1f));
		ui_interface->declare(&fHslider1, "5", "");
		ui_interface->declare(&fHslider1, "tooltip", "T60 = time (in seconds) to decay 60dB in middle band");
		ui_interface->declare(&fHslider1, "unit", "s");
		ui_interface->addHorizontalSlider("Mid RT60", &fHslider1, FAUSTFLOAT(2.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(8.0f), FAUSTFLOAT(0.1f));
		ui_interface->declare(&fHslider0, "6", "");
		ui_interface->declare(&fHslider0, "tooltip", "Mix amount");
		ui_interface->declare(&fHslider0, "unit", "percentage");
		ui_interface->addHorizontalSlider("Mix", &fHslider0, FAUSTFLOAT(5e+01f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1e+02f), FAUSTFLOAT(0.1f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* input0 = inputs[0];
		FAUSTFLOAT* input1 = inputs[1];
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = static_cast<float>(fHslider0);
		float fSlow1 = 1.0f - 0.01f * fSlow0;
		float fSlow2 = static_cast<float>(fHslider1);
		float fSlow3 = 0.00525f * (fSlow0 / std::sqrt(fSlow2));
		float fSlow4 = std::tan(std::max<float>(0.0f, std::min<float>(fConst1 * static_cast<float>(fHslider2), 1.5676547f)));
		float fSlow5 = fSlow4 * std::min<float>(3.4028235e+38f, 1.0f / (fSlow4 + 1.0f));
		float fSlow6 = 2.0f * fSlow5;
		float fSlow7 = std::exp(-(fConst3 / fSlow2));
		float fSlow8 = zita_rev1_faustpower2_f(fSlow7);
		float fSlow9 = static_cast<float>(fHslider3);
		float fSlow10 = ((fSlow9 > fConst4) ? -1.0f : std::cos(fConst5 * fSlow9));
		float fSlow11 = 1.0f - fSlow8 * fSlow10;
		float fSlow12 = 1.0f - fSlow8;
		float fSlow13 = fSlow11 / fSlow12 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow11) / zita_rev1_faustpower2_f(fSlow12) + -1.0f));
		float fSlow14 = static_cast<float>(fHslider4);
		float fSlow15 = std::exp(-(fConst3 / fSlow14)) / fSlow7 + -1.0f;
		int iSlow16 = static_cast<int>(std::min<float>(32768.0f, std::max<float>(0.0f, std::floor(fConst6 * (static_cast<float>(fHslider5) + -2e+01f) + 0.5f))));
		float fSlow17 = std::exp(-(fConst11 / fSlow2));
		float fSlow18 = zita_rev1_faustpower2_f(fSlow17);
		float fSlow19 = 1.0f - fSlow10 * fSlow18;
		float fSlow20 = 1.0f - fSlow18;
		float fSlow21 = fSlow19 / fSlow20 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow19) / zita_rev1_faustpower2_f(fSlow20) + -1.0f));
		float fSlow22 = std::exp(-(fConst11 / fSlow14)) / fSlow17 + -1.0f;
		float fSlow23 = std::exp(-(fConst16 / fSlow2));
		float fSlow24 = zita_rev1_faustpower2_f(fSlow23);
		float fSlow25 = 1.0f - fSlow10 * fSlow24;
		float fSlow26 = 1.0f - fSlow24;
		float fSlow27 = fSlow25 / fSlow26 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow25) / zita_rev1_faustpower2_f(fSlow26) + -1.0f));
		float fSlow28 = std::exp(-(fConst16 / fSlow14)) / fSlow23 + -1.0f;
		float fSlow29 = std::exp(-(fConst21 / fSlow2));
		float fSlow30 = zita_rev1_faustpower2_f(fSlow29);
		float fSlow31 = 1.0f - fSlow10 * fSlow30;
		float fSlow32 = 1.0f - fSlow30;
		float fSlow33 = fSlow31 / fSlow32 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow31) / zita_rev1_faustpower2_f(fSlow32) + -1.0f));
		float fSlow34 = std::exp(-(fConst21 / fSlow14)) / fSlow29 + -1.0f;
		float fSlow35 = std::exp(-(fConst26 / fSlow2));
		float fSlow36 = zita_rev1_faustpower2_f(fSlow35);
		float fSlow37 = 1.0f - fSlow10 * fSlow36;
		float fSlow38 = 1.0f - fSlow36;
		float fSlow39 = fSlow37 / fSlow38 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow37) / zita_rev1_faustpower2_f(fSlow38) + -1.0f));
		float fSlow40 = std::exp(-(fConst26 / fSlow14)) / fSlow35 + -1.0f;
		float fSlow41 = std::exp(-(fConst31 / fSlow2));
		float fSlow42 = zita_rev1_faustpower2_f(fSlow41);
		float fSlow43 = 1.0f - fSlow10 * fSlow42;
		float fSlow44 = 1.0f - fSlow42;
		float fSlow45 = fSlow43 / fSlow44 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow43) / zita_rev1_faustpower2_f(fSlow44) + -1.0f));
		float fSlow46 = std::exp(-(fConst31 / fSlow14)) / fSlow41 + -1.0f;
		float fSlow47 = std::exp(-(fConst36 / fSlow2));
		float fSlow48 = zita_rev1_faustpower2_f(fSlow47);
		float fSlow49 = 1.0f - fSlow10 * fSlow48;
		float fSlow50 = 1.0f - fSlow48;
		float fSlow51 = fSlow49 / fSlow50 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow49) / zita_rev1_faustpower2_f(fSlow50) + -1.0f));
		float fSlow52 = std::exp(-(fConst36 / fSlow14)) / fSlow47 + -1.0f;
		float fSlow53 = std::exp(-(fConst41 / fSlow2));
		float fSlow54 = zita_rev1_faustpower2_f(fSlow53);
		float fSlow55 = 1.0f - fSlow10 * fSlow54;
		float fSlow56 = 1.0f - fSlow54;
		float fSlow57 = fSlow55 / fSlow56 - std::sqrt(std::max<float>(0.0f, zita_rev1_faustpower2_f(fSlow55) / zita_rev1_faustpower2_f(fSlow56) + -1.0f));
		float fSlow58 = std::exp(-(fConst41 / fSlow14)) / fSlow53 + -1.0f;
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			float fTemp0 = static_cast<float>(input0[i0]);
			fVec0[IOTA0 & 16383] = fTemp0;
			float fTemp1 = fRec40[1] - fRec0[1];
			fRec0[0] = fRec0[1] + fSlow6 * fTemp1;
			float fRec1 = fRec0[1] + fSlow5 * fTemp1;
			float fTemp2 = fSlow7 * (fRec40[1] + fSlow15 * fRec1);
			fVec1[0] = fTemp2;
			fRec2[0] = fSlow13 * (fRec2[1] + std::min<float>(3.4028235e+38f, fVec1[1] - fTemp2));
			float fTemp3 = 0.3f * fVec0[(faust_wrap_sub(IOTA0, iSlow16)) & 16383];
			fVec2[IOTA0 & 32767] = 1e-20f + 0.35355338f * (fTemp2 + fRec2[0]);
			float fTemp4 = fTemp3 - 0.6f * fRec3[1] + fVec2[(faust_wrap_sub(IOTA0, iConst8)) & 32767];
			fVec3[IOTA0 & 4095] = fTemp4;
			fRec3[0] = fVec3[(faust_wrap_sub(IOTA0, iConst9)) & 4095];
			float fRec4 = 0.6f * fTemp4;
			float fTemp5 = fRec44[1] - fRec5[1];
			fRec5[0] = fRec5[1] + fSlow6 * fTemp5;
			float fRec6 = fRec5[1] + fSlow5 * fTemp5;
			float fTemp6 = fSlow17 * (fRec44[1] + fSlow22 * fRec6);
			fVec4[0] = fTemp6;
			fRec7[0] = fSlow21 * (fRec7[1] + std::min<float>(3.4028235e+38f, fVec4[1] - fTemp6));
			float fTemp7 = static_cast<float>(input1[i0]);
			fVec5[IOTA0 & 16383] = fTemp7;
			float fTemp8 = 0.3f * fVec5[(faust_wrap_sub(IOTA0, iSlow16)) & 16383];
			fVec6[IOTA0 & 65535] = 1e-20f + 0.35355338f * (fTemp6 + fRec7[0]);
			float fTemp9 = fTemp8 - 0.6f * fRec8[1] + fVec6[(faust_wrap_sub(IOTA0, iConst13)) & 65535];
			fVec7[IOTA0 & 8191] = fTemp9;
			fRec8[0] = fVec7[(faust_wrap_sub(IOTA0, iConst14)) & 8191];
			float fRec9 = 0.6f * fTemp9;
			float fTemp10 = fRec42[1] - fRec10[1];
			fRec10[0] = fRec10[1] + fSlow6 * fTemp10;
			float fRec11 = fRec10[1] + fSlow5 * fTemp10;
			float fTemp11 = fSlow23 * (fRec42[1] + fSlow28 * fRec11);
			fVec8[0] = fTemp11;
			fRec12[0] = fSlow27 * (fRec12[1] + std::min<float>(3.4028235e+38f, fVec8[1] - fTemp11));
			fVec9[IOTA0 & 32767] = 1e-20f + 0.35355338f * (fTemp11 + fRec12[0]);
			float fTemp12 = fVec9[(faust_wrap_sub(IOTA0, iConst18)) & 32767] - (fTemp3 + 0.6f * fRec13[1]);
			fVec10[IOTA0 & 8191] = fTemp12;
			fRec13[0] = fVec10[(faust_wrap_sub(IOTA0, iConst19)) & 8191];
			float fRec14 = 0.6f * fTemp12;
			float fTemp13 = fRec46[1] - fRec15[1];
			fRec15[0] = fRec15[1] + fSlow6 * fTemp13;
			float fRec16 = fRec15[1] + fSlow5 * fTemp13;
			float fTemp14 = fSlow29 * (fRec46[1] + fSlow34 * fRec16);
			fVec11[0] = fTemp14;
			fRec17[0] = fSlow33 * (fRec17[1] + std::min<float>(3.4028235e+38f, fVec11[1] - fTemp14));
			fVec12[IOTA0 & 32767] = 1e-20f + 0.35355338f * (fTemp14 + fRec17[0]);
			float fTemp15 = fVec12[(faust_wrap_sub(IOTA0, iConst23)) & 32767] - (fTemp8 + 0.6f * fRec18[1]);
			fVec13[IOTA0 & 4095] = fTemp15;
			fRec18[0] = fVec13[(faust_wrap_sub(IOTA0, iConst24)) & 4095];
			float fRec19 = 0.6f * fTemp15;
			float fTemp16 = fRec41[1] - fRec20[1];
			fRec20[0] = fRec20[1] + fSlow6 * fTemp16;
			float fRec21 = fRec20[1] + fSlow5 * fTemp16;
			float fTemp17 = fSlow35 * (fRec41[1] + fSlow40 * fRec21);
			fVec14[0] = fTemp17;
			fRec22[0] = fSlow39 * (fRec22[1] + std::min<float>(3.4028235e+38f, fVec14[1] - fTemp17));
			fVec15[IOTA0 & 65535] = 1e-20f + 0.35355338f * (fTemp17 + fRec22[0]);
			float fTemp18 = fTemp3 + 0.6f * fRec23[1] + fVec15[(faust_wrap_sub(IOTA0, iConst28)) & 65535];
			fVec16[IOTA0 & 8191] = fTemp18;
			fRec23[0] = fVec16[(faust_wrap_sub(IOTA0, iConst29)) & 8191];
			float fRec24 = -(0.6f * fTemp18);
			float fTemp19 = fRec45[1] - fRec25[1];
			fRec25[0] = fRec25[1] + fSlow6 * fTemp19;
			float fRec26 = fRec25[1] + fSlow5 * fTemp19;
			float fTemp20 = fSlow41 * (fRec45[1] + fSlow46 * fRec26);
			fVec17[0] = fTemp20;
			fRec27[0] = fSlow45 * (fRec27[1] + std::min<float>(3.4028235e+38f, fVec17[1] - fTemp20));
			fVec18[IOTA0 & 65535] = 1e-20f + 0.35355338f * (fTemp20 + fRec27[0]);
			float fTemp21 = fTemp8 + 0.6f * fRec28[1] + fVec18[(faust_wrap_sub(IOTA0, iConst33)) & 65535];
			fVec19[IOTA0 & 8191] = fTemp21;
			fRec28[0] = fVec19[(faust_wrap_sub(IOTA0, iConst34)) & 8191];
			float fRec29 = -(0.6f * fTemp21);
			float fTemp22 = fRec43[1] - fRec30[1];
			fRec30[0] = fRec30[1] + fSlow6 * fTemp22;
			float fRec31 = fRec30[1] + fSlow5 * fTemp22;
			float fTemp23 = fSlow47 * (fRec43[1] + fSlow52 * fRec31);
			fVec20[0] = fTemp23;
			fRec32[0] = fSlow51 * (fRec32[1] + std::min<float>(3.4028235e+38f, fVec20[1] - fTemp23));
			fVec21[IOTA0 & 65535] = 1e-20f + 0.35355338f * (fTemp23 + fRec32[0]);
			float fTemp24 = 0.6f * fRec33[1] + fVec21[(faust_wrap_sub(IOTA0, iConst38)) & 65535];
			fVec22[IOTA0 & 8191] = fTemp24 - fTemp3;
			fRec33[0] = fVec22[(faust_wrap_sub(IOTA0, iConst39)) & 8191];
			float fRec34 = 0.6f * (fTemp3 - fTemp24);
			float fTemp25 = fRec47[1] - fRec35[1];
			fRec35[0] = fRec35[1] + fSlow6 * fTemp25;
			float fRec36 = fRec35[1] + fSlow5 * fTemp25;
			float fTemp26 = fSlow53 * (fRec47[1] + fSlow58 * fRec36);
			fVec23[0] = fTemp26;
			fRec37[0] = fSlow57 * (fRec37[1] + std::min<float>(3.4028235e+38f, fVec23[1] - fTemp26));
			fVec24[IOTA0 & 65535] = 1e-20f + 0.35355338f * (fTemp26 + fRec37[0]);
			float fTemp27 = 0.6f * fRec38[1] + fVec24[(faust_wrap_sub(IOTA0, iConst43)) & 65535];
			fVec25[IOTA0 & 4095] = fTemp27 - fTemp8;
			fRec38[0] = fVec25[(faust_wrap_sub(IOTA0, iConst44)) & 4095];
			float fRec39 = 0.6f * (fTemp8 - fTemp27);
			float fTemp28 = fRec3[1] + fRec8[1];
			float fTemp29 = fRec18[1] + fRec13[1] + fTemp28;
			fRec40[0] = fRec39 + fRec34 + fRec29 + fRec24 + fRec19 + fRec14 + fRec9 + fRec4 + fRec38[1] + fRec33[1] + fRec28[1] + fRec23[1] + fTemp29;
			fRec41[0] = fRec19 + fRec14 + fRec9 + fRec4 + fTemp29 - (fRec39 + fRec34 + fRec29 + fRec24 + fRec38[1] + fRec33[1] + fRec23[1] + fRec28[1]);
			float fTemp30 = fRec13[1] + fRec18[1];
			fRec42[0] = fRec29 + fRec24 + fRec9 + fRec4 + fRec28[1] + fRec23[1] + fTemp28 - (fRec39 + fRec34 + fRec19 + fRec14 + fRec38[1] + fRec33[1] + fTemp30);
			fRec43[0] = fRec39 + fRec34 + fRec9 + fRec4 + fRec38[1] + fRec33[1] + fTemp28 - (fRec29 + fRec24 + fRec19 + fRec14 + fRec28[1] + fRec23[1] + fTemp30);
			float fTemp31 = fRec3[1] + fRec13[1];
			float fTemp32 = fRec8[1] + fRec18[1];
			fRec44[0] = fRec34 + fRec24 + fRec14 + fRec4 + fRec33[1] + fRec23[1] + fTemp31 - (fRec39 + fRec29 + fRec19 + fRec9 + fRec38[1] + fRec28[1] + fTemp32);
			fRec45[0] = fRec39 + fRec29 + fRec14 + fRec4 + fRec38[1] + fRec28[1] + fTemp31 - (fRec34 + fRec24 + fRec19 + fRec9 + fRec33[1] + fRec23[1] + fTemp32);
			float fTemp33 = fRec3[1] + fRec18[1];
			float fTemp34 = fRec8[1] + fRec13[1];
			fRec46[0] = fRec39 + fRec24 + fRec19 + fRec4 + fRec38[1] + fRec23[1] + fTemp33 - (fRec34 + fRec29 + fRec14 + fRec9 + fRec33[1] + fRec28[1] + fTemp34);
			fRec47[0] = fRec34 + fRec29 + fRec19 + fRec4 + fRec33[1] + fRec28[1] + fTemp33 - (fRec39 + fRec24 + fRec14 + fRec9 + fRec38[1] + fRec23[1] + fTemp34);
			output0[i0] = static_cast<FAUSTFLOAT>(fSlow1 * fTemp0 + fSlow3 * (fRec41[0] + fRec42[0]));
			output1[i0] = static_cast<FAUSTFLOAT>(fSlow1 * fTemp7 + fSlow3 * (fRec41[0] - fRec42[0]));
			IOTA0 = faust_wrap_add(IOTA0, 1);
			fRec0[1] = fRec0[0];
			fVec1[1] = fVec1[0];
			fRec2[1] = fRec2[0];
			fRec3[1] = fRec3[0];
			fRec5[1] = fRec5[0];
			fVec4[1] = fVec4[0];
			fRec7[1] = fRec7[0];
			fRec8[1] = fRec8[0];
			fRec10[1] = fRec10[0];
			fVec8[1] = fVec8[0];
			fRec12[1] = fRec12[0];
			fRec13[1] = fRec13[0];
			fRec15[1] = fRec15[0];
			fVec11[1] = fVec11[0];
			fRec17[1] = fRec17[0];
			fRec18[1] = fRec18[0];
			fRec20[1] = fRec20[0];
			fVec14[1] = fVec14[0];
			fRec22[1] = fRec22[0];
			fRec23[1] = fRec23[0];
			fRec25[1] = fRec25[0];
			fVec17[1] = fVec17[0];
			fRec27[1] = fRec27[0];
			fRec28[1] = fRec28[0];
			fRec30[1] = fRec30[0];
			fVec20[1] = fVec20[0];
			fRec32[1] = fRec32[0];
			fRec33[1] = fRec33[0];
			fRec35[1] = fRec35[0];
			fVec23[1] = fVec23[0];
			fRec37[1] = fRec37[0];
			fRec38[1] = fRec38[0];
			fRec40[1] = fRec40[0];
			fRec41[1] = fRec41[0];
			fRec42[1] = fRec42[0];
			fRec43[1] = fRec43[0];
			fRec44[1] = fRec44[0];
			fRec45[1] = fRec45[0];
			fRec46[1] = fRec46[0];
			fRec47[1] = fRec47[0];
		}
	}

};

/*************************** END USER SECTION *****************************/

/******************* BEGIN ARCHITECTURE SECTION (part 2/2) ***************/

#include <memory>
#include <mutex>

namespace zrythm_faust
{

  /** Creates a new instance of the generated DSP class. */
  std::unique_ptr<zrythm::plugins::faust::dsp> create_zita_rev1 ()
  {
    return std::make_unique<zita_rev1> ();
  }

  /**
   * Calls the static classInit() for the given sample rate.
   *
   * classInit() fills static tables shared by all instances of the class, so it
   * is only called when needed: on first use, or when the sample rate changes
   * (processing is stopped during preparation, so this cannot race with
   * compute()).
   */
  void class_init_zita_rev1 (int sample_rate)
  {
    static std::mutex mutex;
    static int        initialized_sample_rate = 0;

    const std::lock_guard lock (mutex);
    if (initialized_sample_rate != sample_rate)
      {
        zita_rev1::classInit (sample_rate);
        initialized_sample_rate = sample_rate;
      }
  }

} // namespace zrythm_faust

/******************** END ARCHITECTURE SECTION (part 2/2) ****************/

#endif
