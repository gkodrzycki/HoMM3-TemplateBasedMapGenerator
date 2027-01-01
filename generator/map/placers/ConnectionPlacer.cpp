#include "./ConnectionPlacer.hpp"

ConnectionPlacer::ConnectionPlacer(Map &map) : map(map) {
    failedRoadConnections.resize(map.getTemplateInfo().getConnections().size(), false);
}

// Named by the zones of the connection, so it stays the same when other connections are added.
RNG ConnectionPlacer::connectionRNG(const string &step, size_t connectionID) {
    auto connections = map.getTemplateInfo().getConnections();
    int zone1        = connections[connectionID].getZone1();
    int zone2        = connections[connectionID].getZone2();
    int sameZones    = 0;
    for (size_t i = 0; i < connectionID; i++) {
        if (connections[i].getZone1() == zone1 && connections[i].getZone2() == zone2)
            sameZones++;
    }
    return map.getRNG().fork(step, {zone1, zone2, sameZones});
}

void ConnectionPlacer::placeRoads() {
    std::map<int, vector<pair<int, int3>>> connectionsPoints = getConnectionsPoints();
    ZoneMap zoneMap                                          = map.getZoneMap();

    // Roads between zones first: an additional town in a zone then does not move them, and with
    // them the roads of the neighbours.
    auto connections = map.getTemplateInfo().getConnections();
    for (size_t connectionID = 0; connectionID < connections.size(); connectionID++) {
        const auto connection = connections[connectionID];
        if (connection.getType() == "teleport" || connection.getType() == "underground")
            continue;

        int3 fromPos = connectionsPoints[connection.getZone1()][0].second;
        int3 destPos = connectionsPoints[connection.getZone2()][0].second;

        vector<int3> path = createPath(fromPos, destPos, connectionRNG("road", connectionID));

        if (path.empty()) {
            map.warn("no road between zones " + to_string(connection.getZone1()) + " and " +
                     to_string(connection.getZone2()) + ", connected with monoliths");
            failedRoadConnections[connectionID] = true;
            continue;
        }

        Road road(2, path, "Road");
        auto roadPtr = make_shared<Road>(road);
        map.addRoad(roadPtr);

        for (const auto &pos : path) {
            map.getTile(pos)->setTileType(TileType::TILE_ROAD);
            int3 posBelow = pos + int3(0, 1, 0);

            if (!map.getTile(posBelow)->isTileType("rTB"))
                map.getTile(posBelow)->setTileType(TileType::TILE_RESERVED);
        }
    }

    for (auto [zoneID, zone] : zoneMap) {
        auto zoneConnectionPoints = connectionsPoints[zoneID];
        for (size_t i = 0; i < zoneConnectionPoints.size(); i++) {
            for (size_t j = i + 1; j < zoneConnectionPoints.size(); j++) {
                int3 fromPos = connectionsPoints[zoneID][i].second;
                int3 destPos = connectionsPoints[zoneID][j].second;

                vector<int3> path =
                    createPath(fromPos, destPos,
                               map.getRNG().fork("road in zone", {zoneID, (int)i, (int)j}));

                if (path.empty()) {
                    map.warn("no road between two towns in zone " + to_string(zoneID));
                    continue;
                }

                Road road(2, path, "Road");
                auto roadPtr = make_shared<Road>(road);
                map.addRoad(roadPtr);

                for (const auto &pos : path) {
                    map.getTile(pos)->setTileType(TileType::TILE_ROAD);
                    int3 posBelow = pos + int3(0, 1, 0);

                    if (!map.getTile(posBelow)->isTileType("rTB"))
                        map.getTile(posBelow)->setTileType(TileType::TILE_RESERVED);
                }
            }
        }
    }
}

void ConnectionPlacer::createMonoliths() {
    int mapWidth                                             = map.getWidth();
    int mapHeight                                            = map.getHeight();
    std::map<int, vector<pair<int, int3>>> connectionsPoints = getConnectionsPoints();

    int connectionCount    = 0;
    int distanceFromCenter = 20; // Distance of monoliths from zone centers to avoid blocking them
    auto connections       = map.getTemplateInfo().getConnections();
    for (size_t connectionID = 0; connectionID < connections.size(); connectionID++) {
        const auto &connection = connections[connectionID];
        if (connection.getType() != "teleport" && !failedRoadConnections[connectionID]) {
            continue;
        }

        int3 centerFromPos = connectionsPoints[connection.getZone1()][0].second;
        int3 centerDestPos = connectionsPoints[connection.getZone2()][0].second;

        int3 size = (connectionCount == 0 || connectionCount == 5) ? int3(1, 1, 1) : int3(2, 1, 1);
        vector<string> realSize = (connectionCount == 0 || connectionCount == 5)
                                      ? vector<string>{"1"}
                                      : vector<string>{"11"};

        // The places nearest to the wanted distance that have room for the monolith and its guard
        auto choosePlace = [&](int zoneID, const int3 &center, const RNG &rng) {
            map.measureDistances(center, zoneID);
            vector<int3> best;
            int bestError = numeric_limits<int>::max();
            for (int x = 0; x < mapWidth; x++) {
                for (int y = 0; y < mapHeight; y++) {
                    int3 pos(x, y, 0);
                    auto tile = map.getTile(pos);
                    if (tile->getZoneID() != zoneID || !tile->isTileType("FO"))
                        continue;
                    int error = abs((int)pos.distance2DMH(center) - distanceFromCenter);
                    if (error > bestError ||
                        reach_dist(map.getSearchCtx(), pos + int3(0, 1, 0)) ==
                            numeric_limits<int>::max() ||
                        map.checkPlacementConflict(pos, size, "BbTRr", int3(1, 1, 0)))
                        continue;
                    if (error < bestError) {
                        bestError = error;
                        best.clear();
                    }
                    best.push_back(pos);
                }
            }
            if (best.empty()) {
                throw runtime_error("No room for a monolith in zone " + to_string(zoneID));
            }
            return rng.pick(best);
        };

        int3 fromPos = choosePlace(connection.getZone1(), centerFromPos,
                                   connectionRNG("monolith from", connectionID));
        int3 destPos = choosePlace(connection.getZone2(), centerDestPos,
                                   connectionRNG("monolith dest", connectionID));

        Object monolithFrom(fromPos, "Monolith", size);
        Object monolithDest(destPos, "Monolith", size);

        auto monolithFromPtr = make_shared<Object>(monolithFrom);
        auto monolithDestPtr = make_shared<Object>(monolithDest);

        map.addMonoliths(monolithFromPtr, monolithDestPtr, connection.getValue());

        map.fixNeighbourTiles(fromPos, size, realSize, map.getTile(fromPos)->getZoneID());
        map.fixNeighbourTiles(destPos, size, realSize, map.getTile(destPos)->getZoneID());
        connectionCount++;
    }
}

vector<int3> ConnectionPlacer::createPath(int3 fromPos, int3 destPos, const RNG &rng) {
    int mapWidth = map.getWidth(), mapHeight = map.getHeight();

    const int TRIES = 5;
    int forcedCount = 0;

    int fromZoneID = map.getTile(fromPos)->getZoneID();
    int destZoneID = map.getTile(destPos)->getZoneID();

    // Chiseled paths state: 0=OPEN, 1=BLOCKED, 2=FORCED
    vector<vector<int>> state(mapWidth, vector<int>(mapHeight, 0));
    for (int x = 0; x < mapWidth; x++) {
        for (int y = 0; y < mapHeight; y++) {
            int3 p(x, y, 0);
            if (x == 0 || x == mapWidth - 1 || y == 0 || y == mapHeight - 1) {
                state[x][y] = 1;
                continue;
            }
            auto tile = map.getTile(p);
            if (!tile || tile->isTileType("T")) {
                state[x][y] = 1;
                continue;
            }
            // Not even on the roads of other zones, a road would then join three zones
            if (tile->getZoneID() != fromZoneID && tile->getZoneID() != destZoneID) {
                state[x][y] = 1;
                continue;
            }
            if (tile->isTileType("r"))
                state[x][y] = 2;
        }
    }

    state[fromPos.x][fromPos.y] = 2;
    state[destPos.x][destPos.y] = 2;
    forcedCount                 = 2;

    // Zone-monotone BFS: once the path crosses into destZoneID it may not return to fromZoneID.
    // Phase 0 = still in fromZone, Phase 1 = crossed into destZone (stays there).
    struct BFSState {
        int type, distance, x, y, phase;
        bool operator<(const BFSState &o) const {
            if (type != o.type)
                return type < o.type;     // prefer lower type (OPEN < BLOCKED < FORCED)
            return distance > o.distance; // prefer shorter distance
        }
    };

    vector<vector<array<bool, 2>>> bfsVis(mapWidth,
                                          vector<array<bool, 2>>(mapHeight, {false, false}));
    vector<vector<array<BFSState, 2>>> bfsPar(
        mapWidth, vector<array<BFSState, 2>>(mapHeight,
                                             {BFSState{-1, -1, -1, -1}, BFSState{-1, -1, -1, -1}}));

    auto zoneBFS = [&](int3 start, int3 goal) -> vector<int3> {
        for (int x = 0; x < mapWidth; x++)
            for (int y = 0; y < mapHeight; y++) {
                bfsVis[x][y] = {false, false};
                bfsPar[x][y] = {BFSState{-1, -1, -1, -1}, BFSState{-1, -1, -1, -1}};
            }

        int startPhase = (map.getTile(start)->getZoneID() == destZoneID) ? 1 : 0;
        bfsVis[start.x][start.y][startPhase] = true;

        priority_queue<BFSState> q;
        q.push({0, 0, start.x, start.y, startPhase});

        while (!q.empty()) {
            auto [currentType, currentDistance, currentX, currentY, currentPhase] = q.top();
            q.pop();

            if (currentX == goal.x && currentY == goal.y && currentPhase == 1) {
                vector<int3> path;
                BFSState state{currentType, currentDistance, currentX, currentY, currentPhase};
                while (state.x != -1) {
                    path.push_back(int3(state.x, state.y, 0));
                    BFSState parentState = bfsPar[state.x][state.y][state.phase];
                    state                = parentState;
                }
                reverse(path.begin(), path.end());
                return path;
            }

            for (int i = 0; i < 4; i++) {
                int3 neighbour = int3(currentX, currentY, 0) + directions4[i];
                if (!isInside(0, 0, mapWidth, mapHeight, neighbour))
                    continue;
                if (state[neighbour.x][neighbour.y] == 1)
                    continue;
                int nbZone = map.getTile(neighbour)->getZoneID();
                int neighbourPhase;
                if (currentPhase == 1) {
                    if (nbZone != destZoneID)
                        continue;
                    neighbourPhase = 1;
                } else {
                    neighbourPhase = (nbZone == destZoneID) ? 1 : 0;
                }
                if (!bfsVis[neighbour.x][neighbour.y][neighbourPhase]) {
                    bfsVis[neighbour.x][neighbour.y][neighbourPhase] = true;
                    bfsPar[neighbour.x][neighbour.y][neighbourPhase] = {
                        currentType, currentDistance, currentX, currentY, currentPhase};
                    int neighbourDistance = currentDistance + 1;
                    int neighbourType     = state[neighbour.x][neighbour.y];
                    q.push({neighbourType, neighbourDistance, neighbour.x, neighbour.y,
                            neighbourPhase});
                }
            }
        }
        return {};
    };

    vector<int3> witness = zoneBFS(fromPos, destPos);
    if (witness.empty())
        return witness;

    vector<vector<bool>> inWitness(mapWidth, vector<bool>(mapHeight, false));
    for (const auto &p : witness)
        inWitness[p.x][p.y] = true;

    vector<int3> openCells;
    for (int x = 0; x < mapWidth; x++)
        for (int y = 0; y < mapHeight; y++)
            if (state[x][y] == 0 && (map.getTile(int3(x, y, 0))->getZoneID() == fromZoneID ||
                                     map.getTile(int3(x, y, 0))->getZoneID() == destZoneID))
                openCells.push_back(int3(x, y, 0));

    // Cells are blocked in the order of their ranks, so a change in one place of the zones does not
    // bend the road everywhere else.
    rng.shuffle(openCells);
    openCells.resize(openCells.size() * 0.3);
    for (const int3 &c : openCells) {
        state[c.x][c.y] = 1;

        if (inWitness[c.x][c.y]) {
            inWitness[c.x][c.y]  = false;
            vector<int3> newPath = zoneBFS(fromPos, destPos);
            if (newPath.empty()) {
                state[c.x][c.y]     = 2;
                inWitness[c.x][c.y] = true;

                forcedCount++;
                if (forcedCount >= TRIES + 2)
                    break;
            } else {
                for (const auto &p : witness)
                    inWitness[p.x][p.y] = false;
                witness = newPath;
                for (const auto &p : witness)
                    inWitness[p.x][p.y] = true;
            }
        }
    }

    return witness;
}

std::map<int, vector<pair<int, int3>>> ConnectionPlacer::getConnectionsPoints() {
    ObjectVector objectVector = map.getObjectVector();
    std::map<int, vector<pair<int, int3>>> connectionsPoints;

    for (const auto &object : objectVector) {
        if (auto townPtr = dynamic_pointer_cast<Town>(object)) {

            // if (townPtr->getOwner() <= 0)
            //     continue;

            int3 townPos  = townPtr->getPosition();
            int3 townSize = townPtr->getSize();
            int3 connectionPointPos(townPos.x - townSize.x / 2, townPos.y,
                                    townPos.z); // Use town's entrance as connection point

            int zoneID = map.getTile(townPos)->getZoneID();

            connectionsPoints[zoneID].push_back({(townPtr->getOwner() > 0), connectionPointPos});
        }
    }

    auto zoneMap = map.getZoneMap();
    for (auto [zoneID, zone] : zoneMap) {
        if (connectionsPoints.find(zoneID) == connectionsPoints.end()) {
            int3 zoneCenter = zone->getCenter();
            connectionsPoints[zoneID].push_back({0, zoneCenter});
        } else {
            // If there are multiple connection points for a zone, sort them so that owned towns are
            // preferred
            sort(connectionsPoints[zoneID].begin(), connectionsPoints[zoneID].end(),
                 [](const pair<int, int3> &a, const pair<int, int3> &b) {
                     return a.first > b.first; // Sort by ownership (owned first)
                 });
        }
    }
    return connectionsPoints;
}
