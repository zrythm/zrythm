/* ------------------------------------------------------------
author: "Zrythm"
copyright: "© 2022 Alexandros Theodotou"
license: "AGPL-3.0-or-later"
name: "Triple Synth"
version: "1.0"
Code generated with Faust 2.95.5 (https://faust.grame.fr)
Compilation options: -a data/plugins/zrythm-arch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn triple_synth -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 0
------------------------------------------------------------ */

#ifndef  __triple_synth_H__
#define  __triple_synth_H__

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
#define FAUSTCLASS triple_synth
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

class triple_synthSIG0 {
	
  private:
	
	int iVec3[2];
	int iRec10[2];
	int fSampleRate;
	
  public:
	
	int getNumInputstriple_synthSIG0() {
		return 0;
	}
	int getNumOutputstriple_synthSIG0() {
		return 1;
	}
	
	void instanceInittriple_synthSIG0(int sample_rate) {
		fSampleRate = sample_rate;
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			iVec3[l6] = 0;
		}
		for (int l7 = 0; l7 < 2; l7 = faust_wrap_add(l7, 1)) {
			iRec10[l7] = 0;
		}
	}
	
	void filltriple_synthSIG0(int count, float* table) {
		for (int i1 = 0; i1 < count; i1 = faust_wrap_add(i1, 1)) {
			iVec3[0] = 1;
			iRec10[0] = (faust_wrap_add(iVec3[1], iRec10[1])) % 65536;
			table[i1] = std::sin(9.58738e-05f * static_cast<float>(iRec10[0]));
			iVec3[1] = iVec3[0];
			iRec10[1] = iRec10[0];
		}
	}

};

static triple_synthSIG0* newtriple_synthSIG0() { return (triple_synthSIG0*)new triple_synthSIG0(); }
static void deletetriple_synthSIG0(triple_synthSIG0* dsp) { delete dsp; }

static float ftbl0triple_synthSIG0[65536];
static float triple_synth_faustpower2_f(float value_f) {
	return value_f * value_f;
}

class triple_synth : public dsp {
	
 private:
	
	int iVec0[2];
	int fSampleRate;
	float fConst0;
	float fConst1;
	float fConst2;
	float fConst3;
	float fConst4;
	float fConst5;
	float fConst6;
	float fConst7;
	float fConst8;
	float fConst9;
	FAUSTFLOAT fHslider0;
	float fVec1[2];
	float fConst10;
	float fRec7[2];
	float fConst11;
	FAUSTFLOAT fHslider1;
	float fVec2[2];
	float fRec8[2];
	FAUSTFLOAT fEntry0;
	float fConst12;
	FAUSTFLOAT fEntry1;
	float fRec9[2];
	float fConst13;
	FAUSTFLOAT fEntry2;
	FAUSTFLOAT fEntry3;
	FAUSTFLOAT fHslider2;
	float fVec4[2];
	float fRec12[2];
	float fConst14;
	FAUSTFLOAT fHslider3;
	float fVec5[2];
	float fRec14[2];
	int iRec15[2];
	int iRec13[2];
	FAUSTFLOAT fHslider4;
	float fVec6[2];
	float fRec16[2];
	int iRec17[2];
	int iRec11[2];
	float fRec18[2];
	float fConst15;
	float fConst16;
	float fConst17;
	int iRec21[2];
	int iRec20[2];
	float fVec7[2];
	int IOTA0;
	float fVec8[4096];
	float fConst18;
	float fRec19[2];
	int iRec23[2];
	int iRec22[2];
	int iRec26[2];
	int iRec25[2];
	float fVec9[2];
	float fVec10[4096];
	float fRec24[2];
	float fRec27[2];
	int iRec29[2];
	int iRec28[2];
	int iRec31[2];
	int iRec30[2];
	FAUSTFLOAT fButton0;
	float fVec11[2];
	float fRec32[2];
	FAUSTFLOAT fHslider5;
	float fVec12[2];
	float fRec33[2];
	FAUSTFLOAT fHslider6;
	float fVec13[2];
	float fRec34[2];
	FAUSTFLOAT fHslider7;
	float fVec14[2];
	float fRec35[2];
	int iRec36[2];
	FAUSTFLOAT fHslider8;
	float fVec15[2];
	float fRec37[2];
	float fRec5[2];
	float fRec6[2];
	float fRec4[2];
	float fRec2[2];
	float fConst19;
	float fRec3[2];
	float fRec0[2];
	float fRec1[2];
	FAUSTFLOAT fHslider9;
	float fVec16[2];
	float fRec39[2];
	int iRec40[2];
	int iRec38[2];
	FAUSTFLOAT fHslider10;
	float fVec17[2];
	float fRec41[2];
	int iRec50[2];
	int iRec49[2];
	int iRec53[2];
	int iRec52[2];
	float fVec18[2];
	float fVec19[4096];
	float fRec51[2];
	int iRec55[2];
	int iRec54[2];
	float fRec47[2];
	float fRec48[2];
	float fRec46[2];
	float fRec44[2];
	float fRec45[2];
	float fRec42[2];
	float fRec43[2];
	
 public:
	triple_synth() {
	}
	
	triple_synth(const triple_synth&) = default;
	
	virtual ~triple_synth() = default;
	
	triple_synth& operator=(const triple_synth&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Zrythm");
		m->declare("basics.lib/name", "Faust Basic Element Library");
		m->declare("basics.lib/version", "1.23.10");
		m->declare("compile_options", "-a data/plugins/zrythm-arch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn triple_synth -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 0");
		m->declare("copyright", "© 2022 Alexandros Theodotou");
		m->declare("description", "Synth with 3 detuned oscillators");
		m->declare("envelopes.lib/adsr:author", "Yann Orlarey and Andrey Bundin");
		m->declare("envelopes.lib/author", "GRAME");
		m->declare("envelopes.lib/copyright", "GRAME");
		m->declare("envelopes.lib/license", "LicenseRef-LGPL-2.1-or-later-with-Faust-exception");
		m->declare("envelopes.lib/name", "Faust Envelope Library");
		m->declare("envelopes.lib/version", "1.3.5");
		m->declare("filename", "triple_synth.dsp");
		m->declare("filters.lib/_tanhalf:author", "Julius O. Smith III");
		m->declare("filters.lib/_tanhalf:license", "MIT");
		m->declare("filters.lib/lowpass0_highpass1:author", "Julius O. Smith III");
		m->declare("filters.lib/lowpass0_highpass1:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/lowpass0_highpass1:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/lowpass:author", "Julius O. Smith III");
		m->declare("filters.lib/lowpass:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/lowpass:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/name", "Faust Filters Library");
		m->declare("filters.lib/pole:author", "Julius O. Smith III");
		m->declare("filters.lib/pole:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/pole:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/resonlp:author", "Julius O. Smith III");
		m->declare("filters.lib/resonlp:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/resonlp:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/svf:author", "Oleg Nesterov");
		m->declare("filters.lib/svf:copyright", "Copyright (C) 2020 Oleg Nesterov <oleg@redhat.com>");
		m->declare("filters.lib/svf:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/tf1s:author", "Julius O. Smith III");
		m->declare("filters.lib/tf1s:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/tf1s:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/tf2s:author", "Julius O. Smith III");
		m->declare("filters.lib/tf2s:copyright", "Copyright (C) 2003-2019 by Julius O. Smith III <jos@ccrma.stanford.edu>");
		m->declare("filters.lib/tf2s:license", "LicenseRef-STK-4.3");
		m->declare("filters.lib/version", "1.13.7");
		m->declare("license", "AGPL-3.0-or-later");
		m->declare("maths.lib/author", "GRAME");
		m->declare("maths.lib/copyright", "GRAME");
		m->declare("maths.lib/license", "LicenseRef-LGPL-2.1-or-later-with-Faust-exception");
		m->declare("maths.lib/name", "Faust Math Library");
		m->declare("maths.lib/version", "2.9.6");
		m->declare("name", "Triple Synth");
		m->declare("nvoices", "16");
		m->declare("options", "[midi:on]");
		m->declare("oscillators.lib/lf_sawpos:author", "Bart Brouns, revised by Stéphane Letz");
		m->declare("oscillators.lib/lf_sawpos:licence", "LicenseRef-STK-4.3");
		m->declare("oscillators.lib/name", "Faust Oscillator Library");
		m->declare("oscillators.lib/saw2ptr:author", "Julius O. Smith III");
		m->declare("oscillators.lib/saw2ptr:license", "LicenseRef-STK-4.3");
		m->declare("oscillators.lib/sawN:author", "Julius O. Smith III");
		m->declare("oscillators.lib/sawN:license", "LicenseRef-STK-4.3");
		m->declare("oscillators.lib/version", "1.9.6");
		m->declare("platform.lib/name", "Generic Platform Library");
		m->declare("platform.lib/version", "1.3.2");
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
		return 0;
	}
	virtual int getNumOutputs() {
		return 2;
	}
	
	static void classInit(int sample_rate) {
		triple_synthSIG0* sig0 = newtriple_synthSIG0();
		sig0->instanceInittriple_synthSIG0(sample_rate);
		sig0->filltriple_synthSIG0(65536, ftbl0triple_synthSIG0);
		deletetriple_synthSIG0(sig0);
	}
	
	virtual void instanceConstants(int sample_rate) {
		fSampleRate = sample_rate;
		fConst0 = std::min<float>(1.92e+05f, std::max<float>(5e+01f, static_cast<float>(fSampleRate)));
		fConst1 = std::tan(std::max<float>(0.0f, std::min<float>(56548.668f / fConst0, 1.5676547f)));
		fConst2 = fConst1 + 0.618034f;
		fConst3 = fConst1 * std::min<float>(3.4028235e+38f, 1.0f / (fConst1 * fConst2 + 1.0f));
		fConst4 = 2.0f * fConst3;
		fConst5 = fConst1 + 1.618034f;
		fConst6 = fConst1 * std::min<float>(3.4028235e+38f, 1.0f / (fConst1 * fConst5 + 1.0f));
		fConst7 = 2.0f * fConst6;
		fConst8 = fConst1 * std::min<float>(3.4028235e+38f, 1.0f / (fConst1 + 1.0f));
		fConst9 = 2.0f * fConst8;
		fConst10 = 1.0f - 44.1f / fConst0;
		fConst11 = 3.1415927f / fConst0;
		fConst12 = 1e+01f / fConst0;
		fConst13 = 4.4e+02f / fConst0;
		fConst14 = 1.0f / fConst0;
		fConst15 = 1.76e+03f / fConst0;
		fConst16 = 1.0f - 48.0f / fConst0;
		fConst17 = 0.25f * fConst0;
		fConst18 = 0.5f * fConst0;
		fConst19 = 2.0f * fConst1;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(1.0f);
		fHslider1 = static_cast<FAUSTFLOAT>(1e+04f);
		fEntry0 = static_cast<FAUSTFLOAT>(1.0f);
		fEntry1 = static_cast<FAUSTFLOAT>(3.0f);
		fEntry2 = static_cast<FAUSTFLOAT>(0.0f);
		fEntry3 = static_cast<FAUSTFLOAT>(2e+02f);
		fHslider2 = static_cast<FAUSTFLOAT>(0.1f);
		fHslider3 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider4 = static_cast<FAUSTFLOAT>(0.0f);
		fButton0 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider5 = static_cast<FAUSTFLOAT>(0.03f);
		fHslider6 = static_cast<FAUSTFLOAT>(1.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(0.3f);
		fHslider8 = static_cast<FAUSTFLOAT>(0.4f);
		fHslider9 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider10 = static_cast<FAUSTFLOAT>(0.0f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iVec0[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			fVec1[l1] = 0.0f;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			fRec7[l2] = 0.0f;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fVec2[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			fRec8[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 2; l5 = faust_wrap_add(l5, 1)) {
			fRec9[l5] = 0.0f;
		}
		for (int l8 = 0; l8 < 2; l8 = faust_wrap_add(l8, 1)) {
			fVec4[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 2; l9 = faust_wrap_add(l9, 1)) {
			fRec12[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			fVec5[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fRec14[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 2; l12 = faust_wrap_add(l12, 1)) {
			iRec15[l12] = 0;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			iRec13[l13] = 0;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fVec6[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fRec16[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			iRec17[l16] = 0;
		}
		for (int l17 = 0; l17 < 2; l17 = faust_wrap_add(l17, 1)) {
			iRec11[l17] = 0;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec18[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			iRec21[l19] = 0;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			iRec20[l20] = 0;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fVec7[l21] = 0.0f;
		}
		IOTA0 = 0;
		for (int l22 = 0; l22 < 4096; l22 = faust_wrap_add(l22, 1)) {
			fVec8[l22] = 0.0f;
		}
		for (int l23 = 0; l23 < 2; l23 = faust_wrap_add(l23, 1)) {
			fRec19[l23] = 0.0f;
		}
		for (int l24 = 0; l24 < 2; l24 = faust_wrap_add(l24, 1)) {
			iRec23[l24] = 0;
		}
		for (int l25 = 0; l25 < 2; l25 = faust_wrap_add(l25, 1)) {
			iRec22[l25] = 0;
		}
		for (int l26 = 0; l26 < 2; l26 = faust_wrap_add(l26, 1)) {
			iRec26[l26] = 0;
		}
		for (int l27 = 0; l27 < 2; l27 = faust_wrap_add(l27, 1)) {
			iRec25[l27] = 0;
		}
		for (int l28 = 0; l28 < 2; l28 = faust_wrap_add(l28, 1)) {
			fVec9[l28] = 0.0f;
		}
		for (int l29 = 0; l29 < 4096; l29 = faust_wrap_add(l29, 1)) {
			fVec10[l29] = 0.0f;
		}
		for (int l30 = 0; l30 < 2; l30 = faust_wrap_add(l30, 1)) {
			fRec24[l30] = 0.0f;
		}
		for (int l31 = 0; l31 < 2; l31 = faust_wrap_add(l31, 1)) {
			fRec27[l31] = 0.0f;
		}
		for (int l32 = 0; l32 < 2; l32 = faust_wrap_add(l32, 1)) {
			iRec29[l32] = 0;
		}
		for (int l33 = 0; l33 < 2; l33 = faust_wrap_add(l33, 1)) {
			iRec28[l33] = 0;
		}
		for (int l34 = 0; l34 < 2; l34 = faust_wrap_add(l34, 1)) {
			iRec31[l34] = 0;
		}
		for (int l35 = 0; l35 < 2; l35 = faust_wrap_add(l35, 1)) {
			iRec30[l35] = 0;
		}
		for (int l36 = 0; l36 < 2; l36 = faust_wrap_add(l36, 1)) {
			fVec11[l36] = 0.0f;
		}
		for (int l37 = 0; l37 < 2; l37 = faust_wrap_add(l37, 1)) {
			fRec32[l37] = 0.0f;
		}
		for (int l38 = 0; l38 < 2; l38 = faust_wrap_add(l38, 1)) {
			fVec12[l38] = 0.0f;
		}
		for (int l39 = 0; l39 < 2; l39 = faust_wrap_add(l39, 1)) {
			fRec33[l39] = 0.0f;
		}
		for (int l40 = 0; l40 < 2; l40 = faust_wrap_add(l40, 1)) {
			fVec13[l40] = 0.0f;
		}
		for (int l41 = 0; l41 < 2; l41 = faust_wrap_add(l41, 1)) {
			fRec34[l41] = 0.0f;
		}
		for (int l42 = 0; l42 < 2; l42 = faust_wrap_add(l42, 1)) {
			fVec14[l42] = 0.0f;
		}
		for (int l43 = 0; l43 < 2; l43 = faust_wrap_add(l43, 1)) {
			fRec35[l43] = 0.0f;
		}
		for (int l44 = 0; l44 < 2; l44 = faust_wrap_add(l44, 1)) {
			iRec36[l44] = 0;
		}
		for (int l45 = 0; l45 < 2; l45 = faust_wrap_add(l45, 1)) {
			fVec15[l45] = 0.0f;
		}
		for (int l46 = 0; l46 < 2; l46 = faust_wrap_add(l46, 1)) {
			fRec37[l46] = 0.0f;
		}
		for (int l47 = 0; l47 < 2; l47 = faust_wrap_add(l47, 1)) {
			fRec5[l47] = 0.0f;
		}
		for (int l48 = 0; l48 < 2; l48 = faust_wrap_add(l48, 1)) {
			fRec6[l48] = 0.0f;
		}
		for (int l49 = 0; l49 < 2; l49 = faust_wrap_add(l49, 1)) {
			fRec4[l49] = 0.0f;
		}
		for (int l50 = 0; l50 < 2; l50 = faust_wrap_add(l50, 1)) {
			fRec2[l50] = 0.0f;
		}
		for (int l51 = 0; l51 < 2; l51 = faust_wrap_add(l51, 1)) {
			fRec3[l51] = 0.0f;
		}
		for (int l52 = 0; l52 < 2; l52 = faust_wrap_add(l52, 1)) {
			fRec0[l52] = 0.0f;
		}
		for (int l53 = 0; l53 < 2; l53 = faust_wrap_add(l53, 1)) {
			fRec1[l53] = 0.0f;
		}
		for (int l54 = 0; l54 < 2; l54 = faust_wrap_add(l54, 1)) {
			fVec16[l54] = 0.0f;
		}
		for (int l55 = 0; l55 < 2; l55 = faust_wrap_add(l55, 1)) {
			fRec39[l55] = 0.0f;
		}
		for (int l56 = 0; l56 < 2; l56 = faust_wrap_add(l56, 1)) {
			iRec40[l56] = 0;
		}
		for (int l57 = 0; l57 < 2; l57 = faust_wrap_add(l57, 1)) {
			iRec38[l57] = 0;
		}
		for (int l58 = 0; l58 < 2; l58 = faust_wrap_add(l58, 1)) {
			fVec17[l58] = 0.0f;
		}
		for (int l59 = 0; l59 < 2; l59 = faust_wrap_add(l59, 1)) {
			fRec41[l59] = 0.0f;
		}
		for (int l60 = 0; l60 < 2; l60 = faust_wrap_add(l60, 1)) {
			iRec50[l60] = 0;
		}
		for (int l61 = 0; l61 < 2; l61 = faust_wrap_add(l61, 1)) {
			iRec49[l61] = 0;
		}
		for (int l62 = 0; l62 < 2; l62 = faust_wrap_add(l62, 1)) {
			iRec53[l62] = 0;
		}
		for (int l63 = 0; l63 < 2; l63 = faust_wrap_add(l63, 1)) {
			iRec52[l63] = 0;
		}
		for (int l64 = 0; l64 < 2; l64 = faust_wrap_add(l64, 1)) {
			fVec18[l64] = 0.0f;
		}
		for (int l65 = 0; l65 < 4096; l65 = faust_wrap_add(l65, 1)) {
			fVec19[l65] = 0.0f;
		}
		for (int l66 = 0; l66 < 2; l66 = faust_wrap_add(l66, 1)) {
			fRec51[l66] = 0.0f;
		}
		for (int l67 = 0; l67 < 2; l67 = faust_wrap_add(l67, 1)) {
			iRec55[l67] = 0;
		}
		for (int l68 = 0; l68 < 2; l68 = faust_wrap_add(l68, 1)) {
			iRec54[l68] = 0;
		}
		for (int l69 = 0; l69 < 2; l69 = faust_wrap_add(l69, 1)) {
			fRec47[l69] = 0.0f;
		}
		for (int l70 = 0; l70 < 2; l70 = faust_wrap_add(l70, 1)) {
			fRec48[l70] = 0.0f;
		}
		for (int l71 = 0; l71 < 2; l71 = faust_wrap_add(l71, 1)) {
			fRec46[l71] = 0.0f;
		}
		for (int l72 = 0; l72 < 2; l72 = faust_wrap_add(l72, 1)) {
			fRec44[l72] = 0.0f;
		}
		for (int l73 = 0; l73 < 2; l73 = faust_wrap_add(l73, 1)) {
			fRec45[l73] = 0.0f;
		}
		for (int l74 = 0; l74 < 2; l74 = faust_wrap_add(l74, 1)) {
			fRec42[l74] = 0.0f;
		}
		for (int l75 = 0; l75 < 2; l75 = faust_wrap_add(l75, 1)) {
			fRec43[l75] = 0.0f;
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
	
	virtual triple_synth* clone() {
		return new triple_synth(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->openVerticalBox("Synth");
		ui_interface->declare(&fEntry2, "midi", "pitchwheel");
		ui_interface->addNumEntry("Pitchwheel", &fEntry2, FAUSTFLOAT(0.0f), FAUSTFLOAT(-2.0f), FAUSTFLOAT(2.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fEntry1, "lv2", "scalepoint Saw 3");
		ui_interface->declare(&fEntry1, "lv2", "scalepoint Sine 0");
		ui_interface->declare(&fEntry1, "lv2", "scalepoint Square 2");
		ui_interface->declare(&fEntry1, "lv2", "scalepoint Triangle 1");
		ui_interface->addNumEntry("Waveform", &fEntry1, FAUSTFLOAT(3.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(3.0f), FAUSTFLOAT(1.0f));
		ui_interface->declare(0, "0", "");
		ui_interface->openHorizontalBox("Envelope");
		ui_interface->declare(&fHslider5, "0", "");
		ui_interface->declare(&fHslider5, "unit", "s");
		ui_interface->addHorizontalSlider("Attack", &fHslider5, FAUSTFLOAT(0.03f), FAUSTFLOAT(0.001f), FAUSTFLOAT(2.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fHslider7, "1", "");
		ui_interface->declare(&fHslider7, "unit", "s");
		ui_interface->addHorizontalSlider("Decay", &fHslider7, FAUSTFLOAT(0.3f), FAUSTFLOAT(0.001f), FAUSTFLOAT(4.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fHslider6, "2", "");
		ui_interface->addHorizontalSlider("Sustain", &fHslider6, FAUSTFLOAT(1.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(0.01f));
		ui_interface->declare(&fHslider8, "3", "");
		ui_interface->declare(&fHslider8, "unit", "s");
		ui_interface->addHorizontalSlider("Release", &fHslider8, FAUSTFLOAT(0.4f), FAUSTFLOAT(0.001f), FAUSTFLOAT(4.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fEntry0, "4", "");
		ui_interface->addNumEntry("gain", &fEntry0, FAUSTFLOAT(1.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(0.01f));
		ui_interface->declare(&fButton0, "5", "");
		ui_interface->addButton("gate", &fButton0);
		ui_interface->closeBox();
		ui_interface->declare(&fHslider9, "10", "");
		ui_interface->declare(&fHslider9, "unit", "Hz");
		ui_interface->addHorizontalSlider("Tremolo Freq", &fHslider9, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(2e+01f), FAUSTFLOAT(0.02f));
		ui_interface->declare(&fHslider10, "11", "");
		ui_interface->addHorizontalSlider("Tremolo Depth", &fHslider10, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(0, "1", "");
		ui_interface->openHorizontalBox("Filter");
		ui_interface->declare(&fHslider1, "0", "");
		ui_interface->declare(&fHslider1, "scale", "log");
		ui_interface->declare(&fHslider1, "tooltip", "Filter cutoff frequency");
		ui_interface->declare(&fHslider1, "unit", "Hz");
		ui_interface->addHorizontalSlider("Cutoff", &fHslider1, FAUSTFLOAT(1e+04f), FAUSTFLOAT(1.1e+02f), FAUSTFLOAT(2e+04f), FAUSTFLOAT(0.01f));
		ui_interface->declare(&fHslider0, "1", "");
		ui_interface->addHorizontalSlider("Cutoff Q", &fHslider0, FAUSTFLOAT(1.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(2e+01f), FAUSTFLOAT(0.1f));
		ui_interface->closeBox();
		ui_interface->declare(&fHslider2, "6", "");
		ui_interface->addHorizontalSlider("Detune", &fHslider2, FAUSTFLOAT(0.1f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fHslider3, "8", "");
		ui_interface->declare(&fHslider3, "unit", "Hz");
		ui_interface->addHorizontalSlider("Vibrato Freq", &fHslider3, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(2e+01f), FAUSTFLOAT(0.02f));
		ui_interface->declare(&fHslider4, "9", "");
		ui_interface->addHorizontalSlider("Vibrato Depth", &fHslider4, FAUSTFLOAT(0.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(0.001f));
		ui_interface->addNumEntry("freq", &fEntry3, FAUSTFLOAT(2e+02f), FAUSTFLOAT(4e+01f), FAUSTFLOAT(2e+03f), FAUSTFLOAT(0.01f));
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = static_cast<float>(fHslider0);
		float fSlow1 = static_cast<float>(fHslider1);
		float fSlow2 = 0.3f * static_cast<float>(fEntry0);
		float fSlow3 = static_cast<float>(fEntry1);
		float fSlow4 = static_cast<float>(fSlow3 >= 2.0f);
		float fSlow5 = static_cast<float>(fEntry2);
		float fSlow6 = 17.31234f * std::log(0.0022727272f * static_cast<float>(fEntry3));
		float fSlow7 = fSlow5 + fSlow6;
		float fSlow8 = static_cast<float>(fHslider2);
		float fSlow9 = fSlow7 - fSlow8;
		float fSlow10 = static_cast<float>(fHslider3);
		float fSlow11 = static_cast<float>(fHslider4);
		float fSlow12 = static_cast<float>(fSlow3 >= 1.0f);
		float fSlow13 = static_cast<float>(fSlow3 >= 3.0f);
		float fSlow14 = static_cast<float>(fButton0);
		float fSlow15 = static_cast<float>(fSlow14 > 0.0f);
		float fSlow16 = static_cast<float>(fHslider5);
		float fSlow17 = static_cast<float>(fHslider6);
		float fSlow18 = 1.0f - fSlow17;
		float fSlow19 = static_cast<float>(fHslider7);
		int iSlow20 = fSlow14 == 0.0f;
		float fSlow21 = static_cast<float>(fHslider8);
		float fSlow22 = static_cast<float>(fHslider9);
		float fSlow23 = static_cast<float>(fHslider10);
		float fSlow24 = fSlow6 + fSlow5 + fSlow8;
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			iVec0[0] = 1;
			fVec1[0] = fSlow0;
			fRec7[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec1[1] - fSlow0) + fRec7[1]);
			float fTemp0 = fSlow0 + fRec7[0];
			float fTemp1 = 1.0f / fTemp0;
			float fTemp2 = std::max<float>(std::fabs(fTemp1), 1.0f);
			fVec2[0] = fSlow1;
			fRec8[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec2[1] - fSlow1) + fRec8[1]);
			float fTemp3 = std::tan(std::max<float>(0.0f, std::min<float>(fConst11 * std::max<float>(2e+01f, std::min<float>(2e+04f, fSlow1 + fRec8[0])), 1.5676547f)));
			float fTemp4 = fTemp2 * fTemp3;
			float fTemp5 = fConst12 + fRec9[1];
			float fTemp6 = fRec9[1] - fConst12;
			fRec9[0] = ((fTemp5 < fSlow4) ? fTemp5 : ((fTemp6 > fSlow4) ? fTemp6 : fSlow4));
			float fTemp7 = 1.0f - fRec9[0];
			int iTemp8 = faust_wrap_sub(1, iVec0[1]);
			fVec4[0] = fSlow8;
			fRec12[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec4[1] - fSlow8) + fRec12[1]);
			fVec5[0] = fSlow10;
			fRec14[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec5[1] - fSlow10) + fRec14[1]);
			float fTemp9 = fConst14 * (fSlow10 + fRec14[0]);
			float fTemp10 = 1.0737418e+09f * (fTemp9 - std::rint(fTemp9));
			float fTemp11 = std::floor(fTemp10);
			int iTemp12 = faust_wrap_add(iRec15[1], static_cast<int>(16777216.0f * (fTemp10 - fTemp11)));
			iRec15[0] = ((iTemp8) ? 0 : iTemp12 & 16777215);
			iRec13[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec13[1], static_cast<int>(fTemp11)), iTemp12 >> 24)) & 1073741823);
			fVec6[0] = fSlow11;
			fRec16[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec6[1] - fSlow11) + fRec16[1]);
			float fTemp13 = ftbl0triple_synthSIG0[std::max<int>(0, std::min<int>(static_cast<int>(0.00390625f * static_cast<float>(iRec13[0] >> 6)), 65535))] * (fSlow11 + fRec16[0]);
			float fTemp14 = std::pow(2.0f, 0.083333336f * (fSlow9 - fRec12[0] + fTemp13));
			float fTemp15 = fConst13 * fTemp14;
			float fTemp16 = 1.0737418e+09f * (fTemp15 - std::rint(fTemp15));
			float fTemp17 = std::floor(fTemp16);
			int iTemp18 = faust_wrap_add(iRec17[1], static_cast<int>(16777216.0f * (fTemp16 - fTemp17)));
			iRec17[0] = ((iTemp8) ? 0 : iTemp18 & 16777215);
			iRec11[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec11[1], static_cast<int>(fTemp17)), iTemp18 >> 24)) & 1073741823);
			float fTemp19 = fConst12 + fRec18[1];
			float fTemp20 = fRec18[1] - fConst12;
			fRec18[0] = ((fTemp19 < fSlow12) ? fTemp19 : ((fTemp20 > fSlow12) ? fTemp20 : fSlow12));
			float fTemp21 = 1.0f - fRec18[0];
			float fTemp22 = static_cast<float>(iVec0[1]);
			float fTemp23 = 4.4e+02f * fTemp14;
			float fTemp24 = std::max<float>(fTemp23, 23.44895f);
			float fTemp25 = std::max<float>(2e+01f, std::fabs(fTemp24));
			float fTemp26 = fConst14 * fTemp25;
			float fTemp27 = 1.0737418e+09f * (fTemp26 - std::rint(fTemp26));
			float fTemp28 = std::floor(fTemp27);
			int iTemp29 = faust_wrap_add(iRec21[1], static_cast<int>(16777216.0f * (fTemp27 - fTemp28)));
			iRec21[0] = ((iTemp8) ? 0 : iTemp29 & 16777215);
			iRec20[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec20[1], static_cast<int>(fTemp28)), iTemp29 >> 24)) & 1073741823);
			float fTemp30 = triple_synth_faustpower2_f(-1.0f + 1.1920929e-07f * static_cast<float>(iRec20[0] >> 6));
			fVec7[0] = fTemp30;
			float fTemp31 = fTemp22 * (fTemp30 - fVec7[1]) / fTemp25;
			fVec8[IOTA0 & 4095] = fTemp31;
			float fTemp32 = std::max<float>(0.0f, std::min<float>(8191.0f, fConst18 / fTemp24));
			int iTemp33 = static_cast<int>(fTemp32);
			float fTemp34 = std::floor(fTemp32);
			float fTemp35 = fTemp31 - fVec8[(faust_wrap_sub(IOTA0, iTemp33)) & 4095] * (1.0f - fTemp32 + fTemp34) - (fTemp32 - fTemp34) * fVec8[(faust_wrap_sub(IOTA0, faust_wrap_add(1, iTemp33))) & 4095];
			fRec19[0] = fConst16 * fRec19[1] + fConst17 * fTemp35;
			float fTemp36 = std::pow(2.0f, 0.083333336f * (fSlow7 + fTemp13));
			float fTemp37 = fConst13 * fTemp36;
			float fTemp38 = 1.0737418e+09f * (fTemp37 - std::rint(fTemp37));
			float fTemp39 = std::floor(fTemp38);
			int iTemp40 = faust_wrap_add(iRec23[1], static_cast<int>(16777216.0f * (fTemp38 - fTemp39)));
			iRec23[0] = ((iTemp8) ? 0 : iTemp40 & 16777215);
			iRec22[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec22[1], static_cast<int>(fTemp39)), iTemp40 >> 24)) & 1073741823);
			float fTemp41 = 4.4e+02f * fTemp36;
			float fTemp42 = std::max<float>(fTemp41, 23.44895f);
			float fTemp43 = std::max<float>(2e+01f, std::fabs(fTemp42));
			float fTemp44 = fConst14 * fTemp43;
			float fTemp45 = 1.0737418e+09f * (fTemp44 - std::rint(fTemp44));
			float fTemp46 = std::floor(fTemp45);
			int iTemp47 = faust_wrap_add(iRec26[1], static_cast<int>(16777216.0f * (fTemp45 - fTemp46)));
			iRec26[0] = ((iTemp8) ? 0 : iTemp47 & 16777215);
			iRec25[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec25[1], static_cast<int>(fTemp46)), iTemp47 >> 24)) & 1073741823);
			float fTemp48 = triple_synth_faustpower2_f(-1.0f + 1.1920929e-07f * static_cast<float>(iRec25[0] >> 6));
			fVec9[0] = fTemp48;
			float fTemp49 = fTemp22 * (fTemp48 - fVec9[1]) / fTemp43;
			fVec10[IOTA0 & 4095] = fTemp49;
			float fTemp50 = std::max<float>(0.0f, std::min<float>(8191.0f, fConst18 / fTemp42));
			int iTemp51 = static_cast<int>(fTemp50);
			float fTemp52 = std::floor(fTemp50);
			float fTemp53 = fTemp49 - fVec10[(faust_wrap_sub(IOTA0, iTemp51)) & 4095] * (1.0f - fTemp50 + fTemp52) - (fTemp50 - fTemp52) * fVec10[(faust_wrap_sub(IOTA0, faust_wrap_add(1, iTemp51))) & 4095];
			fRec24[0] = fConst16 * fRec24[1] + fConst17 * fTemp53;
			float fTemp54 = fTemp21 * ftbl0triple_synthSIG0[std::max<int>(0, std::min<int>(static_cast<int>(0.00390625f * static_cast<float>(iRec22[0] >> 6)), 65535))] + fConst15 * fRec18[0] * fTemp36 * fRec24[0];
			float fTemp55 = fConst12 + fRec27[1];
			float fTemp56 = fRec27[1] - fConst12;
			fRec27[0] = ((fTemp55 < fSlow13) ? fTemp55 : ((fTemp56 > fSlow13) ? fTemp56 : fSlow13));
			float fTemp57 = 1.0f - fRec27[0];
			float fTemp58 = std::fabs(fTemp23);
			float fTemp59 = fConst14 * fTemp58;
			float fTemp60 = 1.0737418e+09f * (fTemp59 - std::floor(fTemp59));
			float fTemp61 = std::floor(fTemp60);
			int iTemp62 = faust_wrap_add(iRec29[1], static_cast<int>(16777216.0f * (fTemp60 - fTemp61)));
			iRec29[0] = iTemp62 & 16777215;
			int iTemp63 = faust_wrap_add(faust_wrap_add(iRec28[1], static_cast<int>(fTemp61)), iTemp62 >> 24);
			int iTemp64 = iTemp63 & 1073741823;
			iRec28[0] = iTemp64;
			float fTemp65 = static_cast<float>(iTemp64);
			float fTemp66 = std::fabs(fTemp41);
			float fTemp67 = fConst14 * fTemp66;
			float fTemp68 = 1.0737418e+09f * (fTemp67 - std::floor(fTemp67));
			float fTemp69 = std::floor(fTemp68);
			int iTemp70 = faust_wrap_add(iRec31[1], static_cast<int>(16777216.0f * (fTemp68 - fTemp69)));
			iRec31[0] = iTemp70 & 16777215;
			int iTemp71 = faust_wrap_add(faust_wrap_add(iRec30[1], static_cast<int>(fTemp69)), iTemp70 >> 24);
			int iTemp72 = iTemp71 & 1073741823;
			iRec30[0] = iTemp72;
			float fTemp73 = static_cast<float>(iTemp72);
			float fTemp74 = fConst17 * fTemp57 * fTemp53 + fRec27[0] * (-1.0f - fTemp67 + 2.0f * ((iTemp71 > 1073741823) ? 1.0f + 9.313226e-10f * fTemp73 * (1.0f - fConst0 / std::max<float>(1.1920929e-07f, fTemp66)) : 9.313226e-10f * fTemp73));
			fVec11[0] = fSlow14;
			fRec32[0] = fSlow15 + fRec32[1] * static_cast<float>(fVec11[1] >= fSlow14);
			fVec12[0] = fSlow16;
			fRec33[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec12[1] - fSlow16) + fRec33[1]);
			float fTemp75 = std::max<float>(1.0f, fConst0 * (fSlow16 + fRec33[0]));
			fVec13[0] = fSlow17;
			fRec34[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec13[1] - fSlow17) + fRec34[1]);
			fVec14[0] = fSlow19;
			fRec35[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec14[1] - fSlow19) + fRec35[1]);
			iRec36[0] = faust_wrap_mul(iSlow20, faust_wrap_add(1, iRec36[1]));
			fVec15[0] = fSlow21;
			fRec37[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec15[1] - fSlow21) + fRec37[1]);
			float fTemp76 = std::max<float>(0.0f, std::min<float>(fRec32[0] / fTemp75, std::max<float>(1.0f + (fSlow18 - fRec34[0]) * (fTemp75 - fRec32[0]) / std::max<float>(1.0f, fConst0 * (fSlow19 + fRec35[0])), fSlow17 + fRec34[0])) * (1.0f - static_cast<float>(iRec36[0]) / std::max<float>(1.0f, fConst0 * (fSlow21 + fRec37[0]))));
			float fTemp77 = std::min<float>(3.4028235e+38f, 1.0f / (1.0f + fTemp3 * (fTemp1 + fTemp3)));
			float fTemp78 = fRec5[1] + fTemp4 * (fSlow2 * (fTemp7 * (ftbl0triple_synthSIG0[std::max<int>(0, std::min<int>(static_cast<int>(0.00390625f * static_cast<float>(iRec11[0] >> 6)), 65535))] * fTemp21 + fConst15 * fTemp14 * fRec18[0] * fRec19[0] + fTemp54) + fRec9[0] * (fConst17 * fTemp35 * fTemp57 + fRec27[0] * (-1.0f - fTemp59 + 2.0f * ((iTemp63 > 1073741823) ? 1.0f + 9.313226e-10f * fTemp65 * (1.0f - fConst0 / std::max<float>(1.1920929e-07f, fTemp58)) : 9.313226e-10f * fTemp65)) + fTemp74)) * fTemp76 - (fRec5[1] / fTemp0 + (fTemp4 * fRec5[1] + fRec6[1]) / fTemp2) / fTemp2) * fTemp77;
			fRec5[0] = 2.0f * fTemp78 - fRec5[1];
			float fTemp79 = fRec6[1] + fTemp4 * fTemp78;
			fRec6[0] = 2.0f * fTemp79 - fRec6[1];
			float fTemp80 = triple_synth_faustpower2_f(fTemp2);
			float fTemp81 = fTemp79 / fTemp80 - fRec4[1];
			fRec4[0] = fRec4[1] + fConst9 * fTemp81;
			float fTemp82 = fRec4[1] + fConst8 * fTemp81 - (fConst5 * fRec2[1] + fRec3[1]);
			fRec2[0] = fRec2[1] + fConst7 * fTemp82;
			float fTemp83 = fRec2[1] + fConst6 * fTemp82;
			fRec3[0] = fRec3[1] + fConst19 * fTemp83;
			float fTemp84 = fRec3[1] + fConst1 * fTemp83 - (fConst2 * fRec0[1] + fRec1[1]);
			fRec0[0] = fRec0[1] + fConst4 * fTemp84;
			float fTemp85 = fRec0[1] + fConst3 * fTemp84;
			fRec1[0] = fRec1[1] + fConst19 * fTemp85;
			fVec16[0] = fSlow22;
			fRec39[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec16[1] - fSlow22) + fRec39[1]);
			float fTemp86 = fConst14 * (fSlow22 + fRec39[0]);
			float fTemp87 = 1.0737418e+09f * (fTemp86 - std::rint(fTemp86));
			float fTemp88 = std::floor(fTemp87);
			int iTemp89 = faust_wrap_add(iRec40[1], static_cast<int>(16777216.0f * (fTemp87 - fTemp88)));
			iRec40[0] = ((iTemp8) ? 0 : iTemp89 & 16777215);
			iRec38[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec38[1], static_cast<int>(fTemp88)), iTemp89 >> 24)) & 1073741823);
			fVec17[0] = fSlow23;
			fRec41[0] = fConst10 * (std::min<float>(3.4028235e+38f, fVec17[1] - fSlow23) + fRec41[1]);
			float fTemp90 = 1.0f + 0.5f * (-1.0f + ftbl0triple_synthSIG0[std::max<int>(0, std::min<int>(static_cast<int>(0.00390625f * static_cast<float>(iRec38[0] >> 6)), 65535))]) * (fSlow23 + fRec41[0]);
			output0[i0] = static_cast<FAUSTFLOAT>((fRec1[1] + fConst1 * fTemp85) * fTemp90);
			float fTemp91 = std::pow(2.0f, 0.083333336f * (fSlow24 + fTemp13 + fRec12[0]));
			float fTemp92 = fConst13 * fTemp91;
			float fTemp93 = 1.0737418e+09f * (fTemp92 - std::rint(fTemp92));
			float fTemp94 = std::floor(fTemp93);
			int iTemp95 = faust_wrap_add(iRec50[1], static_cast<int>(16777216.0f * (fTemp93 - fTemp94)));
			iRec50[0] = ((iTemp8) ? 0 : iTemp95 & 16777215);
			iRec49[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec49[1], static_cast<int>(fTemp94)), iTemp95 >> 24)) & 1073741823);
			float fTemp96 = 4.4e+02f * fTemp91;
			float fTemp97 = std::max<float>(fTemp96, 23.44895f);
			float fTemp98 = std::max<float>(2e+01f, std::fabs(fTemp97));
			float fTemp99 = fConst14 * fTemp98;
			float fTemp100 = 1.0737418e+09f * (fTemp99 - std::rint(fTemp99));
			float fTemp101 = std::floor(fTemp100);
			int iTemp102 = faust_wrap_add(iRec53[1], static_cast<int>(16777216.0f * (fTemp100 - fTemp101)));
			iRec53[0] = ((iTemp8) ? 0 : iTemp102 & 16777215);
			iRec52[0] = ((iTemp8) ? 0 : (faust_wrap_add(faust_wrap_add(iRec52[1], static_cast<int>(fTemp101)), iTemp102 >> 24)) & 1073741823);
			float fTemp103 = triple_synth_faustpower2_f(-1.0f + 1.1920929e-07f * static_cast<float>(iRec52[0] >> 6));
			fVec18[0] = fTemp103;
			float fTemp104 = fTemp22 * (fTemp103 - fVec18[1]) / fTemp98;
			fVec19[IOTA0 & 4095] = fTemp104;
			float fTemp105 = std::max<float>(0.0f, std::min<float>(8191.0f, fConst18 / fTemp97));
			int iTemp106 = static_cast<int>(fTemp105);
			float fTemp107 = std::floor(fTemp105);
			float fTemp108 = fTemp104 - fVec19[(faust_wrap_sub(IOTA0, iTemp106)) & 4095] * (1.0f - fTemp105 + fTemp107) - (fTemp105 - fTemp107) * fVec19[(faust_wrap_sub(IOTA0, faust_wrap_add(1, iTemp106))) & 4095];
			fRec51[0] = fConst16 * fRec51[1] + fConst17 * fTemp108;
			float fTemp109 = std::fabs(fTemp96);
			float fTemp110 = fConst14 * fTemp109;
			float fTemp111 = 1.0737418e+09f * (fTemp110 - std::floor(fTemp110));
			float fTemp112 = std::floor(fTemp111);
			int iTemp113 = faust_wrap_add(iRec55[1], static_cast<int>(16777216.0f * (fTemp111 - fTemp112)));
			iRec55[0] = iTemp113 & 16777215;
			int iTemp114 = faust_wrap_add(faust_wrap_add(iRec54[1], static_cast<int>(fTemp112)), iTemp113 >> 24);
			int iTemp115 = iTemp114 & 1073741823;
			iRec54[0] = iTemp115;
			float fTemp116 = static_cast<float>(iTemp115);
			float fTemp117 = fRec47[1] + fTemp4 * fTemp77 * (fSlow2 * fTemp76 * (fTemp7 * (fTemp54 + fTemp21 * ftbl0triple_synthSIG0[std::max<int>(0, std::min<int>(static_cast<int>(0.00390625f * static_cast<float>(iRec49[0] >> 6)), 65535))] + fConst15 * fRec18[0] * fTemp91 * fRec51[0]) + fRec9[0] * (fTemp74 + fConst17 * fTemp57 * fTemp108 + fRec27[0] * (-1.0f - fTemp110 + 2.0f * ((iTemp114 > 1073741823) ? 1.0f + 9.313226e-10f * fTemp116 * (1.0f - fConst0 / std::max<float>(1.1920929e-07f, fTemp109)) : 9.313226e-10f * fTemp116)))) - (fRec47[1] / fTemp0 + (fTemp4 * fRec47[1] + fRec48[1]) / fTemp2) / fTemp2);
			fRec47[0] = 2.0f * fTemp117 - fRec47[1];
			float fTemp118 = fRec48[1] + fTemp4 * fTemp117;
			fRec48[0] = 2.0f * fTemp118 - fRec48[1];
			float fTemp119 = fTemp118 / fTemp80 - fRec46[1];
			fRec46[0] = fRec46[1] + fConst9 * fTemp119;
			float fTemp120 = fRec46[1] + fConst8 * fTemp119 - (fConst5 * fRec44[1] + fRec45[1]);
			fRec44[0] = fRec44[1] + fConst7 * fTemp120;
			float fTemp121 = fRec44[1] + fConst6 * fTemp120;
			fRec45[0] = fRec45[1] + fConst19 * fTemp121;
			float fTemp122 = fRec45[1] + fConst1 * fTemp121 - (fConst2 * fRec42[1] + fRec43[1]);
			fRec42[0] = fRec42[1] + fConst4 * fTemp122;
			float fTemp123 = fRec42[1] + fConst3 * fTemp122;
			fRec43[0] = fRec43[1] + fConst19 * fTemp123;
			output1[i0] = static_cast<FAUSTFLOAT>(fTemp90 * (fRec43[1] + fConst1 * fTemp123));
			iVec0[1] = iVec0[0];
			fVec1[1] = fVec1[0];
			fRec7[1] = fRec7[0];
			fVec2[1] = fVec2[0];
			fRec8[1] = fRec8[0];
			fRec9[1] = fRec9[0];
			fVec4[1] = fVec4[0];
			fRec12[1] = fRec12[0];
			fVec5[1] = fVec5[0];
			fRec14[1] = fRec14[0];
			iRec15[1] = iRec15[0];
			iRec13[1] = iRec13[0];
			fVec6[1] = fVec6[0];
			fRec16[1] = fRec16[0];
			iRec17[1] = iRec17[0];
			iRec11[1] = iRec11[0];
			fRec18[1] = fRec18[0];
			iRec21[1] = iRec21[0];
			iRec20[1] = iRec20[0];
			fVec7[1] = fVec7[0];
			IOTA0 = faust_wrap_add(IOTA0, 1);
			fRec19[1] = fRec19[0];
			iRec23[1] = iRec23[0];
			iRec22[1] = iRec22[0];
			iRec26[1] = iRec26[0];
			iRec25[1] = iRec25[0];
			fVec9[1] = fVec9[0];
			fRec24[1] = fRec24[0];
			fRec27[1] = fRec27[0];
			iRec29[1] = iRec29[0];
			iRec28[1] = iRec28[0];
			iRec31[1] = iRec31[0];
			iRec30[1] = iRec30[0];
			fVec11[1] = fVec11[0];
			fRec32[1] = fRec32[0];
			fVec12[1] = fVec12[0];
			fRec33[1] = fRec33[0];
			fVec13[1] = fVec13[0];
			fRec34[1] = fRec34[0];
			fVec14[1] = fVec14[0];
			fRec35[1] = fRec35[0];
			iRec36[1] = iRec36[0];
			fVec15[1] = fVec15[0];
			fRec37[1] = fRec37[0];
			fRec5[1] = fRec5[0];
			fRec6[1] = fRec6[0];
			fRec4[1] = fRec4[0];
			fRec2[1] = fRec2[0];
			fRec3[1] = fRec3[0];
			fRec0[1] = fRec0[0];
			fRec1[1] = fRec1[0];
			fVec16[1] = fVec16[0];
			fRec39[1] = fRec39[0];
			iRec40[1] = iRec40[0];
			iRec38[1] = iRec38[0];
			fVec17[1] = fVec17[0];
			fRec41[1] = fRec41[0];
			iRec50[1] = iRec50[0];
			iRec49[1] = iRec49[0];
			iRec53[1] = iRec53[0];
			iRec52[1] = iRec52[0];
			fVec18[1] = fVec18[0];
			fRec51[1] = fRec51[0];
			iRec55[1] = iRec55[0];
			iRec54[1] = iRec54[0];
			fRec47[1] = fRec47[0];
			fRec48[1] = fRec48[0];
			fRec46[1] = fRec46[0];
			fRec44[1] = fRec44[0];
			fRec45[1] = fRec45[0];
			fRec42[1] = fRec42[0];
			fRec43[1] = fRec43[0];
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
  std::unique_ptr<zrythm::plugins::faust::dsp> create_triple_synth ()
  {
    return std::make_unique<triple_synth> ();
  }

  /**
   * Calls the static classInit() for the given sample rate.
   *
   * classInit() fills static tables shared by all instances of the class, so it
   * is only called when needed: on first use, or when the sample rate changes
   * (processing is stopped during preparation, so this cannot race with
   * compute()).
   */
  void class_init_triple_synth (int sample_rate)
  {
    static std::mutex mutex;
    static int        initialized_sample_rate = 0;

    const std::lock_guard lock (mutex);
    if (initialized_sample_rate != sample_rate)
      {
        triple_synth::classInit (sample_rate);
        initialized_sample_rate = sample_rate;
      }
  }

} // namespace zrythm_faust

/******************** END ARCHITECTURE SECTION (part 2/2) ****************/

#endif
