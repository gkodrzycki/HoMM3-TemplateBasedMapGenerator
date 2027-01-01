#include "./Random.hpp"

// splitmix64 step: spreads every input bit over the whole result
static uint64_t mix(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

static uint64_t combine(uint64_t key, uint64_t value) { return mix(key ^ mix(value)); }

static uint64_t hashText(const string &text) {
    uint64_t h = 0xcbf29ce484222325ULL; // FNV-1a
    for (unsigned char c : text)
        h = (h ^ c) * 0x100000001b3ULL;
    return h;
}

RNG::RNG() : RNG((int)random_device{}()) {}

RNG::RNG(int seed) : RNG(mix((uint32_t)seed), seed) {}

RNG::RNG(uint64_t key, int originalSeed)
    : key(key), gen((uint32_t)(key >> 32)), originalSeed(originalSeed) {}

void RNG::setSeed(int seed) { *this = RNG(seed); }

int RNG::getOriginalSeed() const { return originalSeed; }

RNG RNG::fork(const string &step, initializer_list<int> ids) const {
    uint64_t k = combine(key, hashText(step));
    for (int id : ids)
        k = combine(k, (uint32_t)id);
    return RNG(k, originalSeed);
}

int RNG::nextInt() {
    uniform_int_distribution<> dis;
    return dis(gen);
}

int RNG::nextInt(int min, int max) {
    uniform_int_distribution<> dis(min, max);
    return dis(gen);
}

float RNG::nextFloat() {
    uniform_real_distribution<> dis;
    return dis(gen);
}

float RNG::nextFloat(float min, float max) {
    uniform_real_distribution<> dis(min, max);
    return dis(gen);
}

double RNG::nextDouble() {
    uniform_real_distribution<> dis;
    return dis(gen);
}

double RNG::nextDouble(double min, double max) {
    uniform_real_distribution<> dis(min, max);
    return dis(gen);
}

double RNG::nextDoubleRounded(double min, double max) {
    uniform_real_distribution<> dis(min, max);

    double value = dis(gen);
    return round(value * 2.0) / 2.0;
}

bool RNG::nextBool() {
    bernoulli_distribution dis;
    return dis(gen);
}

bool RNG::nextBool(float probability) {
    bernoulli_distribution dis(probability);
    return dis(gen);
}

int RNG::getSeed() { return gen(); }

uint64_t RNG::rank(const string &item) const { return combine(key, hashText(item)); }

uint64_t RNG::rank(const int3 &item) const {
    return combine(combine(key, (uint32_t)item.x), (uint64_t)(uint32_t)item.y << 32 | (uint32_t)item.z);
}

int RNG::pickWeighted(const vector<string> &names, const vector<double> &weights) const {
    // Exponential race: the item that arrives first at rate weights[i] wins with a probability
    // proportional to its rate.
    int best        = -1;
    double bestTime = numeric_limits<double>::infinity();
    for (size_t i = 0; i < names.size(); i++) {
        double u    = ((rank(names[i]) >> 11) + 1) * 0x1p-53; // in (0, 1]
        double time = weights[i] > 0 ? -log(u) / weights[i] : bestTime;
        if (time < bestTime) {
            bestTime = time;
            best     = (int)i;
        }
    }
    if (best == -1) {
        throw runtime_error("Total weight must be positive");
    }
    return best;
}
