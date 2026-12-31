#pragma once

#include "./Global.hpp"

// Random numbers that depend on what they decide, not on how many were drawn before.
//
// Every decision gets its own generator with fork(), made from the seed, the name of the step and
// the ids of the thing that is decided (zone, tile, ...). A changed setting then changes only the
// decisions that use it. The generator kept in Map is const, so it can be forked but not drawn
// from.
class RNG {
  public:
    RNG();
    RNG(int seed);
    void setSeed(int seed);
    int getOriginalSeed() const;

    RNG fork(const string &step, initializer_list<int> ids = {}) const;

    int nextInt();
    int nextInt(int min, int max);
    float nextFloat();
    float nextFloat(float min, float max);
    double nextDouble();
    double nextDouble(double min, double max);
    double nextDoubleRounded(double min, double max);
    bool nextBool();
    bool nextBool(float probability);
    int getSeed();

    // A fixed random number for an item. Items of a list are chosen and ordered by it, so the
    // result stays the same when other items join or leave the list.
    uint64_t rank(const string &item) const;
    uint64_t rank(const int3 &item) const;

    // Every different item has the same chance.
    template <typename T> const T &pick(const vector<T> &items) const;
    template <typename T, typename KeyFn> const T &pick(const vector<T> &items, KeyFn key) const;
    // The chance of names[i] is proportional to weights[i].
    int pickWeighted(const vector<string> &names, const vector<double> &weights) const;
    template <typename T> void shuffle(vector<T> &items) const;
    template <typename T, typename KeyFn> void shuffle(vector<T> &items, KeyFn key) const;
    template <typename T> T getRandomFromVector(vector<T> &vec);
    template <typename T> int getRandomWeightedIndex(const vector<T> &weights);

  private:
    RNG(uint64_t key, int originalSeed);

    uint64_t key;
    mt19937 gen;
    int originalSeed;
};

template <typename T, typename KeyFn>
const T &RNG::pick(const vector<T> &items, KeyFn keyOf) const {
    if (items.empty()) {
        throw runtime_error("Cannot get random element from an empty vector");
    }
    size_t best       = 0;
    uint64_t bestRank = rank(keyOf(items[0]));
    for (size_t i = 1; i < items.size(); i++) {
        uint64_t r = rank(keyOf(items[i]));
        if (r > bestRank) {
            best     = i;
            bestRank = r;
        }
    }
    return items[best];
}

template <typename T> const T &RNG::pick(const vector<T> &items) const {
    return pick(items, [](const T &item) -> const T & { return item; });
}

template <typename T, typename KeyFn> void RNG::shuffle(vector<T> &items, KeyFn keyOf) const {
    vector<pair<uint64_t, T>> ranked;
    ranked.reserve(items.size());
    for (const T &item : items)
        ranked.push_back({rank(keyOf(item)), item});
    stable_sort(ranked.begin(), ranked.end(),
                [](const auto &a, const auto &b) { return a.first > b.first; });
    for (size_t i = 0; i < items.size(); i++)
        items[i] = ranked[i].second;
}

template <typename T> void RNG::shuffle(vector<T> &items) const {
    shuffle(items, [](const T &item) -> const T & { return item; });
}

template <typename T> T RNG::getRandomFromVector(vector<T> &vec) {
    if (vec.empty()) {
        throw runtime_error("Cannot get random element from an empty vector");
    }
    return vec[nextInt(0, vec.size() - 1)];
}

template <typename T> int RNG::getRandomWeightedIndex(const vector<T> &weights) {
    if (weights.empty()) {
        throw runtime_error("Cannot get random weighted index from an empty vector");
    }

    T totalWeight = accumulate(weights.begin(), weights.end(), static_cast<T>(0));
    if (totalWeight <= 0) {
        throw runtime_error("Total weight must be positive");
    }

    uniform_real_distribution<T> dis(0, totalWeight);
    T randomValue = dis(gen);

    T cumulativeWeight = 0;
    for (size_t i = 0; i < weights.size(); ++i) {
        cumulativeWeight += weights[i];
        if (randomValue < cumulativeWeight) {
            return static_cast<int>(i);
        }
    }

    return static_cast<int>(weights.size() - 1);
}
