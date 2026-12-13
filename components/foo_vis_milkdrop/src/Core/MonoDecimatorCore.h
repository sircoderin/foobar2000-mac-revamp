//
//  MonoDecimatorCore.h
//  foo_vis_milkdrop
//
//  Streaming downmix to mono plus box-average decimation, the one decimation
//  used by the track analysis (whole buffer) and the background decoder
//  (chunk by chunk). Pure C++ (no SDK, no AppKit).
//
//  Each frame's channels are averaged (non-finite samples count as 0); every
//  `factor` mono samples give one output sample, their mean. The partial
//  window carries across push calls, so any chunking gives the same output;
//  a trailing partial window is dropped.
//

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace vj {

class MonoDecimator {
public:
    explicit MonoDecimator(size_t factor) : m_factor(std::max<size_t>(1, factor)) {}

    size_t factor() const { return m_factor; }

    void reserve(size_t outputSamples) { m_out.reserve(outputSamples); }

    // `data`: `frames` interleaved frames of `channels` samples (float or double).
    template <typename Sample>
    void push(const Sample *data, size_t frames, unsigned channels) {
        if (!data || channels == 0) return;
        for (size_t i = 0; i < frames; i++) {
            double mono;
            if (channels == 1) {
                const float v = (float)data[i];
                mono = std::isfinite(v) ? v : 0.0f;
            } else {
                double sum = 0;
                for (unsigned c = 0; c < channels; c++) {
                    const float v = (float)data[i * channels + c];
                    sum += std::isfinite(v) ? v : 0.0f;
                }
                mono = sum / (double)channels;
            }
            m_sum += mono;
            if (++m_count == m_factor) {
                m_out.push_back((float)(m_sum / (double)m_factor));
                m_sum = 0;
                m_count = 0;
            }
        }
    }

    const std::vector<float> &samples() const { return m_out; }

private:
    size_t m_factor;
    double m_sum = 0;
    size_t m_count = 0;
    std::vector<float> m_out;
};

} // namespace vj
