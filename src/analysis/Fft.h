#pragma once

#include <complex>
#include <vector>

namespace geiss4pi {

// In-place iterative radix-2 Cooley-Tukey FFT. `data.size()` must be a power of two.
void fft(std::vector<std::complex<float>>& data);

} // namespace geiss4pi
