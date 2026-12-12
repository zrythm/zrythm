// SPDX-FileCopyrightText: © 2018-2021, 2023-2024, 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cmath>
#include <cstdio>
#include <cstring>

#include "utils/math_utils.h"

namespace zrythm::utils::math
{

float
calculate_rms_amp (const float * buf, const uint32_t nframes)
{
  float sum = 0;
  float sample = 0;
  for (unsigned int i = 0; i < nframes; i += RMS_FRAMES)
    {
      sample = buf[i];
      sum += (sample * sample);
    }
  return std::sqrt (sum / ((float) nframes / (float) RMS_FRAMES));
}

bool
is_string_valid_float (const std::string &str, float * ret)
{
  int   len;
  float dummy = 0.0;
  if (
    sscanf (str.c_str (), "%f %n", &dummy, &len) == 1
    && len == (int) strlen (str.c_str ()))
    {
      if (ret != nullptr)
        {
          *ret = dummy;
        }
      return true;
    }
  else
    return false;
}

} // namespace zrythm::utils::math
