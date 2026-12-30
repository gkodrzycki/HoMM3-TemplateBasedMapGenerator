#include "./luaUtils/luaHelpers.hpp"

#include "./global/Global.hpp"
#include "./global/Random.hpp"
#include "./map/Map.hpp"
#include "./templateInfo/TemplateInfo.hpp"

#include <csignal>
#include <sys/resource.h>
#include <unistd.h>

struct Arguments {
    int seed             = 0;
    bool hasSeed         = false;
    int debug            = 0;
    int timeLimit        = 60;
    string templateName  = "JebusCross.json";
    string saveLocation  = "";
    string scriptName    = "generated_script.lua";
    string logName       = "";
};

const string USAGE = R"(Generator [options]
  --template FILE    template to use (JebusCross.json)
  --seed N           same seed, same map (a random one)
  --location FILE    the .h3m file to write (~/.local/share/vcmi/Maps/test.h3m)
  --script FILE      the Lua script that writes the map (generated_script.lua); two generators that
                     run at the same time in one folder need different ones
  --log FILE         also write the seed, the zones, the guards and the warnings as JSON
  --time-limit N     stop after N seconds of processor time, 0 for never (60)
  --debug N          0 to 3, print more
The folder it runs in must have stats/ and dist/homm3lua.so.
Exit code: 0 the map is written, 1 no map (the last line of stderr says why), 2 time limit.
)";

// Text in quotes for Lua
string luaString(const string &text) {
    string out = "'";
    for (char c : text) {
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        if (c == '\'' || c == '\\')
            out += '\\';
        if (c != '\r')
            out += c;
    }
    return out + "'";
}

void generateLuaScript(Map &map, const string &saveLocation, const string &scriptName) {
    TemplateInfo templateInfo = map.getTemplateInfo();

    ofstream luaFile(scriptName);
    if (!luaFile.is_open())
        throw runtime_error("Failed to create " + scriptName);
    AddHeader(luaFile);

    luaFile << "local instance = homm3lua.new(homm3lua.FORMAT_ROE,homm3lua.SIZE_"
            << encodeMapSize(map.getWidth(), map.getHeight()) << ")\n";

    luaFile << "instance:name(" << luaString(templateInfo.getName()) << ")\n";
    luaFile << "instance:description(" << luaString(templateInfo.getDescription()) << ")\n";

    // TODO: think about better handling difficulty
    string difficulty = "easy";
    transform(difficulty.begin(), difficulty.end(), difficulty.begin(), ::toupper);
    luaFile << "instance:difficulty(homm3lua.DIFFICULTY_" << difficulty << ")\n\n";

    AddTerrain(luaFile);
    AddTerrainTiles(luaFile, map);

    AddTowns(luaFile, map);

    AddBorderObstacles(luaFile, map);

    AddRoads(luaFile, map);

    AddMonoliths(luaFile, map);

    AddMines(luaFile, map);

    AddCreatures(luaFile, map);

    AddTreasures(luaFile, map);

    AddPandoraBoxes(luaFile, map);

    luaFile << "instance:write(" << luaString(saveLocation) << ")\n";

    luaFile.close();
    if (!luaFile)
        throw runtime_error("Failed to write " + scriptName);
}

void executeLuaScript(const string &scriptName) {
    lua_State *L = luaL_newstate();
    luaL_openlibs(L);

    string error;
    if (luaL_dofile(L, scriptName.c_str())) {
        const char *message = lua_tostring(L, -1);
        error               = message ? message : "unknown error";
    }
    lua_close(L);
    if (!error.empty())
        throw runtime_error("Lua script " + scriptName + ": " + error);
}

void writeLog(Map &map, const string &logName) {
    json log;
    log["seed"]     = map.getRNG().getOriginalSeed();
    log["size"]     = map.getWidth();
    log["warnings"] = map.getWarnings();
    for (int y = 0; y < map.getHeight(); y++) {
        vector<int> row;
        for (int x = 0; x < map.getWidth(); x++)
            row.push_back(map.getTile(int3(x, y, 0))->getZoneID());
        log["zones"].push_back(row);
    }
    for (const auto &[zoneID, zone] : map.getZoneMap()) {
        int3 center = zone->getCenter();
        log["centers"].push_back({zoneID, center.x, center.y});
    }
    log["guards"] = json::array();
    for (const auto &guard : map.getCreatureVector()) {
        int3 pos = guard->getPosition();
        log["guards"].push_back(
            {pos.x, pos.y, getEnumName(guard->getCreatureType()), guard->getQuantity()});
    }
    ofstream file(logName);
    file << log << "\n";
    if (!file)
        throw runtime_error("Failed to write " + logName);
}

json readTemplate(const string &filename) {
    ifstream file(filename);
    if (!file.is_open())
        throw runtime_error("Failed to open template " + filename);
    try {
        return json::parse(file);
    } catch (const json::parse_error &e) {
        throw runtime_error("Template " + filename + " is not valid JSON: " + e.what());
    }
}

Arguments parseArguments(int argc, char *argv[]) {
    Arguments args;
    for (int i = 1; i < argc; i++) {
        string option = argv[i];
        if (option == "--help" || option == "-h") {
            cout << USAGE;
            exit(0);
        }
        if (i + 1 == argc)
            throw runtime_error("Unknown option or missing value: " + option);
        string value = argv[++i];
        auto number  = [&]() {
            size_t used = 0;
            int n       = 0;
            try {
                n = stoi(value, &used);
            } catch (const exception &) {
                used = 0;
            }
            if (used == 0 || used != value.size())
                throw runtime_error(option + " needs a whole number, not '" + value + "'");
            return n;
        };
        if (option == "--seed") {
            args.seed    = number();
            args.hasSeed = true;
        } else if (option == "--location") {
            args.saveLocation = value;
        } else if (option == "--debug") {
            args.debug = number();
        } else if (option == "--template") {
            args.templateName = value;
        } else if (option == "--script") {
            args.scriptName = value;
        } else if (option == "--log") {
            args.logName = value;
        } else if (option == "--time-limit") {
            args.timeLimit = number();
        } else {
            throw runtime_error("Unknown option: " + option);
        }
    }
    if (args.saveLocation.empty()) {
        const char *home = getenv("HOME");
        if (!home)
            throw runtime_error("Give the map file with --location, HOME is not set");
        args.saveLocation = string(home) + "/.local/share/vcmi/Maps/test.h3m";
    }
    return args;
}

// A step that never ends must not keep a processor busy forever.
void setTimeLimit(int seconds) {
    if (seconds <= 0)
        return;
    signal(SIGXCPU, [](int) {
        const char message[] = "Error: time limit reached, no map made\n";
        ssize_t written      = write(STDERR_FILENO, message, sizeof(message) - 1);
        _exit(written >= 0 ? 2 : 3);
    });
    rlimit limit{(rlim_t)seconds, (rlim_t)seconds + 5};
    setrlimit(RLIMIT_CPU, &limit);
}

void run(const Arguments &args) {
    TemplateInfo templateInfo(args.debug);
    templateInfo.deserialize(readTemplate(args.templateName));
    if (templateInfo.getDebug() > 2)
        templateInfo.print();

    RNG rng = args.hasSeed ? RNG(args.seed) : RNG();
    Map map(rng, templateInfo);
    map.generateMap();

    if (templateInfo.getDebug() > 0) {
        cerr << "========== MAP ==========\n";
        map.printMap(templateInfo.getDebug());
        cerr << "Map printed!\n";
    }

    generateLuaScript(map, args.saveLocation, args.scriptName);
    executeLuaScript(args.scriptName);
    if (!args.logName.empty())
        writeLog(map, args.logName);
    cout << "Seed " << rng.getOriginalSeed() << ": map saved to " << args.saveLocation << "\n";
}

int main(int argc, char *argv[]) {
    try {
        Arguments args = parseArguments(argc, argv);
        setTimeLimit(args.timeLimit);
        run(args);
    } catch (const exception &e) {
        cerr << "Error: " << e.what() << endl;
        return 1;
    }
    return 0;
}
