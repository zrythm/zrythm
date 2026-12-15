/* ------------------------------------------------------------
author: "Zrythm"
copyright: "© 2022 Alexandros Theodotou"
license: "AGPL-3.0-or-later"
name: "Phaser"
version: "1.0"
Code generated with Faust 2.95.5 (https://faust.grame.fr)
Compilation options: -a data/plugins/zrythm-arch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn phaser -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 0
------------------------------------------------------------ */

#ifndef  __phaser_H__
#define  __phaser_H__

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

/* link with : "" */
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
#define FAUSTCLASS phaser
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

static float phaser_faustpower2_f(float value_f) {
	return value_f * value_f;
}
static float phaser_faustpower3_f(float value_f) {
	return value_f * value_f * value_f;
}

class phaser : public dsp {
	
 private:
	
	FAUSTFLOAT fHslider0;
	FAUSTFLOAT fCheckbox0;
	FAUSTFLOAT fHslider1;
	FAUSTFLOAT fCheckbox1;
	int iVec0[2];
	int fSampleRate;
	float fConst0;
	float fConst1;
	FAUSTFLOAT fHslider2;
	float fConst2;
	FAUSTFLOAT fHslider3;
	FAUSTFLOAT fHslider4;
	FAUSTFLOAT fHslider5;
	int iRec14[2];
	int iRec13[2];
	FAUSTFLOAT fHslider6;
	float fRec1[2];
	float fRec2[2];
	FAUSTFLOAT fHslider7;
	float fVec1[2];
	float fRec15[2];
	float fRec4[2];
	float fRec5[2];
	float fRec7[2];
	float fRec8[2];
	float fRec10[2];
	float fRec11[2];
	float fRec12[2];
	float fRec17[2];
	float fRec18[2];
	float fRec20[2];
	float fRec21[2];
	float fRec23[2];
	float fRec24[2];
	float fRec26[2];
	float fRec27[2];
	float fRec28[2];
	
 public:
	phaser() {
	}
	
	phaser(const phaser&) = default;
	
	virtual ~phaser() = default;
	
	phaser& operator=(const phaser&) = default;
	
	void metadata(Meta* m) { 
		m->declare("author", "Zrythm");
		m->declare("basics.lib/name", "Faust Basic Element Library");
		m->declare("basics.lib/version", "1.23.10");
		m->declare("compile_options", "-a data/plugins/zrythm-arch.cpp -lang cpp -fpga-mem-th 4 -ct 1 -cn phaser -es 1 -mcd 16 -mdd 1024 -mdy 33 -single -ftz 0");
		m->declare("copyright", "© 2022 Alexandros Theodotou");
		m->declare("description", "Phaser effect");
		m->declare("filename", "phaser.dsp");
		m->declare("license", "AGPL-3.0-or-later");
		m->declare("maths.lib/author", "GRAME");
		m->declare("maths.lib/copyright", "GRAME");
		m->declare("maths.lib/license", "LicenseRef-LGPL-2.1-or-later-with-Faust-exception");
		m->declare("maths.lib/name", "Faust Math Library");
		m->declare("maths.lib/version", "2.9.6");
		m->declare("name", "Phaser");
		m->declare("oscillators.lib/lf_sawpos:author", "Bart Brouns, revised by Stéphane Letz");
		m->declare("oscillators.lib/lf_sawpos:licence", "LicenseRef-STK-4.3");
		m->declare("oscillators.lib/name", "Faust Oscillator Library");
		m->declare("oscillators.lib/version", "1.9.6");
		m->declare("phaflangers.lib/name", "Faust Phaser and Flanger Library");
		m->declare("phaflangers.lib/version", "1.1.4");
		m->declare("platform.lib/name", "Generic Platform Library");
		m->declare("platform.lib/version", "1.3.2");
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
		fConst2 = 1.0f / fConst0;
	}
	
	virtual void instanceResetUserInterface() {
		fHslider0 = static_cast<FAUSTFLOAT>(0.0f);
		fCheckbox0 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider1 = static_cast<FAUSTFLOAT>(1.0f);
		fCheckbox1 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider2 = static_cast<FAUSTFLOAT>(1e+03f);
		fHslider3 = static_cast<FAUSTFLOAT>(1e+02f);
		fHslider4 = static_cast<FAUSTFLOAT>(8e+02f);
		fHslider5 = static_cast<FAUSTFLOAT>(0.5f);
		fHslider6 = static_cast<FAUSTFLOAT>(0.0f);
		fHslider7 = static_cast<FAUSTFLOAT>(1.5f);
	}
	
	virtual void instanceClear() {
		for (int l0 = 0; l0 < 2; l0 = faust_wrap_add(l0, 1)) {
			iVec0[l0] = 0;
		}
		for (int l1 = 0; l1 < 2; l1 = faust_wrap_add(l1, 1)) {
			iRec14[l1] = 0;
		}
		for (int l2 = 0; l2 < 2; l2 = faust_wrap_add(l2, 1)) {
			iRec13[l2] = 0;
		}
		for (int l3 = 0; l3 < 2; l3 = faust_wrap_add(l3, 1)) {
			fRec1[l3] = 0.0f;
		}
		for (int l4 = 0; l4 < 2; l4 = faust_wrap_add(l4, 1)) {
			fRec2[l4] = 0.0f;
		}
		for (int l5 = 0; l5 < 2; l5 = faust_wrap_add(l5, 1)) {
			fVec1[l5] = 0.0f;
		}
		for (int l6 = 0; l6 < 2; l6 = faust_wrap_add(l6, 1)) {
			fRec15[l6] = 0.0f;
		}
		for (int l7 = 0; l7 < 2; l7 = faust_wrap_add(l7, 1)) {
			fRec4[l7] = 0.0f;
		}
		for (int l8 = 0; l8 < 2; l8 = faust_wrap_add(l8, 1)) {
			fRec5[l8] = 0.0f;
		}
		for (int l9 = 0; l9 < 2; l9 = faust_wrap_add(l9, 1)) {
			fRec7[l9] = 0.0f;
		}
		for (int l10 = 0; l10 < 2; l10 = faust_wrap_add(l10, 1)) {
			fRec8[l10] = 0.0f;
		}
		for (int l11 = 0; l11 < 2; l11 = faust_wrap_add(l11, 1)) {
			fRec10[l11] = 0.0f;
		}
		for (int l12 = 0; l12 < 2; l12 = faust_wrap_add(l12, 1)) {
			fRec11[l12] = 0.0f;
		}
		for (int l13 = 0; l13 < 2; l13 = faust_wrap_add(l13, 1)) {
			fRec12[l13] = 0.0f;
		}
		for (int l14 = 0; l14 < 2; l14 = faust_wrap_add(l14, 1)) {
			fRec17[l14] = 0.0f;
		}
		for (int l15 = 0; l15 < 2; l15 = faust_wrap_add(l15, 1)) {
			fRec18[l15] = 0.0f;
		}
		for (int l16 = 0; l16 < 2; l16 = faust_wrap_add(l16, 1)) {
			fRec20[l16] = 0.0f;
		}
		for (int l17 = 0; l17 < 2; l17 = faust_wrap_add(l17, 1)) {
			fRec21[l17] = 0.0f;
		}
		for (int l18 = 0; l18 < 2; l18 = faust_wrap_add(l18, 1)) {
			fRec23[l18] = 0.0f;
		}
		for (int l19 = 0; l19 < 2; l19 = faust_wrap_add(l19, 1)) {
			fRec24[l19] = 0.0f;
		}
		for (int l20 = 0; l20 < 2; l20 = faust_wrap_add(l20, 1)) {
			fRec26[l20] = 0.0f;
		}
		for (int l21 = 0; l21 < 2; l21 = faust_wrap_add(l21, 1)) {
			fRec27[l21] = 0.0f;
		}
		for (int l22 = 0; l22 < 2; l22 = faust_wrap_add(l22, 1)) {
			fRec28[l22] = 0.0f;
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
	
	virtual phaser* clone() {
		return new phaser(*this);
	}
	
	virtual int getSampleRate() {
		return fSampleRate;
	}
	
	virtual void buildUserInterface(UI* ui_interface) {
		ui_interface->declare(0, "tooltip", "Reference:         https://ccrma.stanford.edu/~jos/pasp/Flanging.html");
		ui_interface->openVerticalBox("PHASER2");
		ui_interface->declare(0, "0", "");
		ui_interface->openHorizontalBox("0x00");
		ui_interface->declare(&fCheckbox1, "1", "");
		ui_interface->addCheckButton("Invert Internal Phaser Sum", &fCheckbox1);
		ui_interface->declare(&fCheckbox0, "2", "");
		ui_interface->addCheckButton("Vibrato Mode", &fCheckbox0);
		ui_interface->closeBox();
		ui_interface->declare(0, "1", "");
		ui_interface->openHorizontalBox("0x00");
		ui_interface->declare(&fHslider5, "1", "");
		ui_interface->declare(&fHslider5, "style", "knob");
		ui_interface->declare(&fHslider5, "unit", "Hz");
		ui_interface->addHorizontalSlider("Speed", &fHslider5, FAUSTFLOAT(0.5f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1e+01f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fHslider1, "2", "");
		ui_interface->declare(&fHslider1, "style", "knob");
		ui_interface->addHorizontalSlider("Notch Depth (Intensity)", &fHslider1, FAUSTFLOAT(1.0f), FAUSTFLOAT(0.0f), FAUSTFLOAT(1.0f), FAUSTFLOAT(0.001f));
		ui_interface->declare(&fHslider6, "3", "");
		ui_interface->declare(&fHslider6, "style", "knob");
		ui_interface->addHorizontalSlider("Feedback Gain", &fHslider6, FAUSTFLOAT(0.0f), FAUSTFLOAT(-0.999f), FAUSTFLOAT(0.999f), FAUSTFLOAT(0.001f));
		ui_interface->closeBox();
		ui_interface->declare(0, "2", "");
		ui_interface->openHorizontalBox("0x00");
		ui_interface->declare(&fHslider2, "1", "");
		ui_interface->declare(&fHslider2, "scale", "log");
		ui_interface->declare(&fHslider2, "style", "knob");
		ui_interface->declare(&fHslider2, "unit", "Hz");
		ui_interface->addHorizontalSlider("Notch width", &fHslider2, FAUSTFLOAT(1e+03f), FAUSTFLOAT(1e+01f), FAUSTFLOAT(5e+03f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider3, "2", "");
		ui_interface->declare(&fHslider3, "scale", "log");
		ui_interface->declare(&fHslider3, "style", "knob");
		ui_interface->declare(&fHslider3, "unit", "Hz");
		ui_interface->addHorizontalSlider("Min Notch1 Freq", &fHslider3, FAUSTFLOAT(1e+02f), FAUSTFLOAT(2e+01f), FAUSTFLOAT(5e+03f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider4, "3", "");
		ui_interface->declare(&fHslider4, "scale", "log");
		ui_interface->declare(&fHslider4, "style", "knob");
		ui_interface->declare(&fHslider4, "unit", "Hz");
		ui_interface->addHorizontalSlider("Max Notch1 Freq", &fHslider4, FAUSTFLOAT(8e+02f), FAUSTFLOAT(2e+01f), FAUSTFLOAT(1e+04f), FAUSTFLOAT(1.0f));
		ui_interface->declare(&fHslider7, "4", "");
		ui_interface->declare(&fHslider7, "style", "knob");
		ui_interface->declare(&fHslider7, "tooltip", "NotchFreq(n+1)/NotchFreq(n)");
		ui_interface->addHorizontalSlider("Notch Freq Ratio", &fHslider7, FAUSTFLOAT(1.5f), FAUSTFLOAT(1.1f), FAUSTFLOAT(4.0f), FAUSTFLOAT(0.001f));
		ui_interface->closeBox();
		ui_interface->declare(0, "3", "");
		ui_interface->openHorizontalBox("0x00");
		ui_interface->declare(&fHslider0, "unit", "dB");
		ui_interface->addHorizontalSlider("Phaser Output Level", &fHslider0, FAUSTFLOAT(0.0f), FAUSTFLOAT(-6e+01f), FAUSTFLOAT(1e+01f), FAUSTFLOAT(0.1f));
		ui_interface->closeBox();
		ui_interface->closeBox();
	}
	
	virtual void compute(int count, FAUSTFLOAT** RESTRICT inputs, FAUSTFLOAT** RESTRICT outputs) {
		FAUSTFLOAT* input0 = inputs[0];
		FAUSTFLOAT* input1 = inputs[1];
		FAUSTFLOAT* output0 = outputs[0];
		FAUSTFLOAT* output1 = outputs[1];
		float fSlow0 = std::pow(1e+01f, 0.05f * static_cast<float>(fHslider0));
		float fSlow1 = ((static_cast<int>(static_cast<float>(fCheckbox0))) ? 2.0f : static_cast<float>(fHslider1));
		float fSlow2 = 0.5f * fSlow1;
		float fSlow3 = fSlow0 * (1.0f - fSlow2);
		float fSlow4 = ((static_cast<int>(static_cast<float>(fCheckbox1))) ? -0.5f * fSlow1 : fSlow2);
		float fSlow5 = 0.5f * std::max<float>(-(fConst1 * static_cast<float>(fHslider2)), -8e+01f);
		float fSlow6 = std::exp(fSlow5);
		float fSlow7 = sinhf(fSlow5);
		float fSlow8 = phaser_faustpower2_f(fSlow6) * phaser_faustpower2_f(fSlow7);
		float fSlow9 = 2.0f * fSlow6 * fSlow7 + 1.0f;
		float fSlow10 = static_cast<float>(fHslider3);
		float fSlow11 = 6.2831855f * fSlow10;
		float fSlow12 = 3.1415927f * (fSlow10 - std::max<float>(fSlow10, static_cast<float>(fHslider4)));
		float fSlow13 = 1.0737418e+09f * fConst2 * static_cast<float>(fHslider5);
		float fSlow14 = std::floor(fSlow13);
		int iSlow15 = static_cast<int>(fSlow14);
		int iSlow16 = static_cast<int>(16777216.0f * (fSlow13 - fSlow14));
		float fSlow17 = fSlow6 * fSlow7 + 1.0f;
		float fSlow18 = fSlow7 * fSlow17;
		float fSlow19 = 8.0f * fSlow6 * fSlow18;
		float fSlow20 = 16.0f * fSlow6;
		float fSlow21 = static_cast<float>(fHslider6);
		float fSlow22 = static_cast<float>(fHslider7);
		for (int i0 = 0; i0 < count; i0 = faust_wrap_add(i0, 1)) {
			float fTemp0 = static_cast<float>(input0[i0]);
			iVec0[0] = 1;
			int iTemp1 = faust_wrap_sub(1, iVec0[1]);
			int iTemp2 = faust_wrap_add(iSlow16, iRec14[1]);
			iRec14[0] = ((iTemp1) ? 0 : iTemp2 & 16777215);
			iRec13[0] = ((iTemp1) ? 0 : (faust_wrap_add(iSlow15, faust_wrap_add(iRec13[1], iTemp2 >> 24))) & 1073741823);
			float fTemp3 = 3.7450704e-07f * static_cast<float>(iRec13[0] >> 6);
			float fTemp4 = fSlow11 - fSlow12 * (1.0f - std::sin(fTemp3));
			float fTemp5 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp4);
			float fTemp6 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp5));
			float fTemp7 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp5));
			float fTemp8 = std::min<float>(3.4028235e+38f, 0.25f / fTemp6);
			float fTemp9 = std::sqrt(4.0f * fTemp7 * fTemp8);
			float fTemp10 = fSlow0 * fTemp0;
			float fTemp11 = fSlow21 * fRec12[1];
			float fTemp12 = fTemp6 * fTemp9 * (fTemp8 * std::min<float>(3.4028235e+38f, 1.0f / fTemp9) * ((4.0f * fTemp7 - fSlow19) * fRec1[1] + fSlow20 * fSlow7 * (fTemp10 + fTemp11) * fSlow17) + fRec2[1]);
			float fTemp13 = fRec1[1] - fTemp12;
			float fRec0 = fTemp13;
			fRec1[0] = fRec1[1] - 2.0f * fTemp12;
			fRec2[0] = fRec2[1] + 2.0f * fTemp9 * fTemp13;
			fVec1[0] = fSlow22;
			fRec15[0] = 0.999f * (std::min<float>(3.4028235e+38f, fVec1[1] - fSlow22) + fRec15[1]);
			float fTemp14 = fSlow22 + fRec15[0];
			float fTemp15 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp4 * fTemp14);
			float fTemp16 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp15));
			float fTemp17 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp15));
			float fTemp18 = std::min<float>(3.4028235e+38f, 0.25f / fTemp16);
			float fTemp19 = std::sqrt(4.0f * fTemp17 * fTemp18);
			float fTemp20 = fTemp16 * fTemp19 * (fTemp18 * std::min<float>(3.4028235e+38f, 1.0f / fTemp19) * ((4.0f * fTemp17 - fSlow19) * fRec4[1] + fSlow20 * fSlow18 * (fTemp10 - fRec0 + fTemp11)) + fRec5[1]);
			float fTemp21 = fRec4[1] - fTemp20;
			float fRec3 = fTemp21;
			fRec4[0] = fRec4[1] - 2.0f * fTemp20;
			fRec5[0] = fRec5[1] + 2.0f * fTemp19 * fTemp21;
			float fTemp22 = phaser_faustpower2_f(fTemp14);
			float fTemp23 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp4 * fTemp22);
			float fTemp24 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp23));
			float fTemp25 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp23));
			float fTemp26 = std::min<float>(3.4028235e+38f, 0.25f / fTemp24);
			float fTemp27 = std::sqrt(4.0f * fTemp25 * fTemp26);
			float fTemp28 = fRec0 + fRec3;
			float fTemp29 = fTemp24 * fTemp27 * (fTemp26 * std::min<float>(3.4028235e+38f, 1.0f / fTemp27) * ((4.0f * fTemp25 - fSlow19) * fRec7[1] + fSlow20 * fSlow18 * (fTemp10 - fTemp28 + fTemp11)) + fRec8[1]);
			float fTemp30 = fRec7[1] - fTemp29;
			float fRec6 = fTemp30;
			fRec7[0] = fRec7[1] - 2.0f * fTemp29;
			fRec8[0] = fRec8[1] + 2.0f * fTemp27 * fTemp30;
			float fTemp31 = phaser_faustpower3_f(fTemp14);
			float fTemp32 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp4 * fTemp31);
			float fTemp33 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp32));
			float fTemp34 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp32));
			float fTemp35 = std::min<float>(3.4028235e+38f, 0.25f / fTemp33);
			float fTemp36 = std::sqrt(4.0f * fTemp34 * fTemp35);
			float fTemp37 = fTemp28 + fRec6;
			float fTemp38 = fTemp33 * fTemp36 * (fTemp35 * std::min<float>(3.4028235e+38f, 1.0f / fTemp36) * ((4.0f * fTemp34 - fSlow19) * fRec10[1] + fSlow20 * fSlow18 * (fTemp10 - fTemp37 + fTemp11)) + fRec11[1]);
			float fTemp39 = fRec10[1] - fTemp38;
			float fRec9 = fTemp39;
			fRec10[0] = fRec10[1] - 2.0f * fTemp38;
			fRec11[0] = fRec11[1] + 2.0f * fTemp36 * fTemp39;
			fRec12[0] = fTemp10 - (fTemp37 + fRec9) + fTemp11;
			output0[i0] = static_cast<FAUSTFLOAT>(fSlow3 * fTemp0 + fSlow4 * fRec12[0]);
			float fTemp40 = static_cast<float>(input1[i0]);
			float fTemp41 = fSlow11 - fSlow12 * (1.0f - std::cos(fTemp3));
			float fTemp42 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp41);
			float fTemp43 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp42));
			float fTemp44 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp42));
			float fTemp45 = std::min<float>(3.4028235e+38f, 0.25f / fTemp43);
			float fTemp46 = std::sqrt(4.0f * fTemp44 * fTemp45);
			float fTemp47 = fSlow0 * fTemp40;
			float fTemp48 = fSlow21 * fRec28[1];
			float fTemp49 = fTemp43 * fTemp46 * (fTemp45 * std::min<float>(3.4028235e+38f, 1.0f / fTemp46) * ((4.0f * fTemp44 - fSlow19) * fRec17[1] + fSlow20 * fSlow18 * (fTemp47 + fTemp48)) + fRec18[1]);
			float fTemp50 = fRec17[1] - fTemp49;
			float fRec16 = fTemp50;
			fRec17[0] = fRec17[1] - 2.0f * fTemp49;
			fRec18[0] = fRec18[1] + 2.0f * fTemp46 * fTemp50;
			float fTemp51 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp14 * fTemp41);
			float fTemp52 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp51));
			float fTemp53 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp51));
			float fTemp54 = std::min<float>(3.4028235e+38f, 0.25f / fTemp52);
			float fTemp55 = std::sqrt(4.0f * fTemp53 * fTemp54);
			float fTemp56 = fTemp52 * fTemp55 * (fTemp54 * std::min<float>(3.4028235e+38f, 1.0f / fTemp55) * ((4.0f * fTemp53 - fSlow19) * fRec20[1] + fSlow20 * fSlow18 * (fTemp47 - fRec16 + fTemp48)) + fRec21[1]);
			float fTemp57 = fRec20[1] - fTemp56;
			float fRec19 = fTemp57;
			fRec20[0] = fRec20[1] - 2.0f * fTemp56;
			fRec21[0] = fRec21[1] + 2.0f * fTemp55 * fTemp57;
			float fTemp58 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp22 * fTemp41);
			float fTemp59 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp58));
			float fTemp60 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp58));
			float fTemp61 = std::min<float>(3.4028235e+38f, 0.25f / fTemp59);
			float fTemp62 = std::sqrt(4.0f * fTemp60 * fTemp61);
			float fTemp63 = fRec16 + fRec19;
			float fTemp64 = fTemp59 * fTemp62 * (fTemp61 * std::min<float>(3.4028235e+38f, 1.0f / fTemp62) * ((4.0f * fTemp60 - fSlow19) * fRec23[1] + fSlow20 * fSlow18 * (fTemp47 - fTemp63 + fTemp48)) + fRec24[1]);
			float fTemp65 = fRec23[1] - fTemp64;
			float fRec22 = fTemp65;
			fRec23[0] = fRec23[1] - 2.0f * fTemp64;
			fRec24[0] = fRec24[1] + 2.0f * fTemp62 * fTemp65;
			float fTemp66 = 0.5f * std::min<float>(2.984513f, fConst2 * fTemp31 * fTemp41);
			float fTemp67 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::cos(fTemp66));
			float fTemp68 = fSlow8 + fSlow9 * phaser_faustpower2_f(std::sin(fTemp66));
			float fTemp69 = std::min<float>(3.4028235e+38f, 0.25f / fTemp67);
			float fTemp70 = std::sqrt(4.0f * fTemp68 * fTemp69);
			float fTemp71 = fTemp63 + fRec22;
			float fTemp72 = fTemp67 * fTemp70 * (fTemp69 * std::min<float>(3.4028235e+38f, 1.0f / fTemp70) * ((4.0f * fTemp68 - fSlow19) * fRec26[1] + fSlow20 * fSlow18 * (fTemp47 - fTemp71 + fTemp48)) + fRec27[1]);
			float fTemp73 = fRec26[1] - fTemp72;
			float fRec25 = fTemp73;
			fRec26[0] = fRec26[1] - 2.0f * fTemp72;
			fRec27[0] = fRec27[1] + 2.0f * fTemp70 * fTemp73;
			fRec28[0] = fTemp47 - (fTemp71 + fRec25) + fTemp48;
			output1[i0] = static_cast<FAUSTFLOAT>(fSlow3 * fTemp40 + fSlow4 * fRec28[0]);
			iVec0[1] = iVec0[0];
			iRec14[1] = iRec14[0];
			iRec13[1] = iRec13[0];
			fRec1[1] = fRec1[0];
			fRec2[1] = fRec2[0];
			fVec1[1] = fVec1[0];
			fRec15[1] = fRec15[0];
			fRec4[1] = fRec4[0];
			fRec5[1] = fRec5[0];
			fRec7[1] = fRec7[0];
			fRec8[1] = fRec8[0];
			fRec10[1] = fRec10[0];
			fRec11[1] = fRec11[0];
			fRec12[1] = fRec12[0];
			fRec17[1] = fRec17[0];
			fRec18[1] = fRec18[0];
			fRec20[1] = fRec20[0];
			fRec21[1] = fRec21[0];
			fRec23[1] = fRec23[0];
			fRec24[1] = fRec24[0];
			fRec26[1] = fRec26[0];
			fRec27[1] = fRec27[0];
			fRec28[1] = fRec28[0];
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
  std::unique_ptr<zrythm::plugins::faust::dsp> create_phaser ()
  {
    return std::make_unique<phaser> ();
  }

  /**
   * Calls the static classInit() for the given sample rate.
   *
   * classInit() fills static tables shared by all instances of the class, so it
   * is only called when needed: on first use, or when the sample rate changes
   * (processing is stopped during preparation, so this cannot race with
   * compute()).
   */
  void class_init_phaser (int sample_rate)
  {
    static std::mutex mutex;
    static int        initialized_sample_rate = 0;

    const std::lock_guard lock (mutex);
    if (initialized_sample_rate != sample_rate)
      {
        phaser::classInit (sample_rate);
        initialized_sample_rate = sample_rate;
      }
  }

} // namespace zrythm_faust

/******************** END ARCHITECTURE SECTION (part 2/2) ****************/

#endif
