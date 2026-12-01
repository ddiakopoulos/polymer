// Integer hashes for shaders. pcg_hash: Jarzynski & Olano 2020 (JCGT 9(3)) "pcg", one LCG step with an RXS-M-XS
// output; the bit-exact twin of plotter-2024 src/common/hash-util.hpp pcg_hash. Include-only (no #version).

uint pcg_hash(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
