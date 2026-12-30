#pragma once

#include "../../global/Global.hpp"
#include "../../global/GridSearch.hpp"
#include "../../mapInfo/Road.hpp"
#include "../Map.hpp"

class Map;

class ConnectionPlacer {
  public:
    ConnectionPlacer(Map &map);

    void placeRoads();
    void createMonoliths();

    vector<int3> createPath(int3 fromPos, int3 destPos, const RNG &rng);
    std::map<int, vector<pair<int, int3>>> getConnectionsPoints();

  private:
    RNG connectionRNG(const string &step, size_t connectionID);

    Map &map;
    vector<bool> failedRoadConnections;
};
