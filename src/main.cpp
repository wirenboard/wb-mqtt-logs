#include <getopt.h>
#include <limits>
#include <wblib/signal_handling.h>

#include "log.h"
#include "log_reader.h"

using namespace std;
using namespace std::chrono;

const auto APP_NAME = "wb-mqtt-logs";

namespace
{
    const int EXIT_INVALIDARGUMENT = 2;

    //! Maximum timeout before forced application termination. Topic cleanup can take a lot of time
    const auto DRIVER_STOP_TIMEOUT_S = chrono::seconds(5);

    void PrintUsage()
    {
        cout << "Usage:" << endl
             << " " << APP_NAME << endl
             << "Options:" << endl
             << "  -d   level     enable debuging output:" << endl
             << "                   1 - logs only;" << endl
             << "                   2 - mqtt only;" << endl
             << "                   3 - both;" << endl
             << "                   negative values - silent mode (-1, -2, -3))" << endl
             << "  -p   port      MQTT broker port (default: 1883)" << endl
             << "  -h,  IP        MQTT broker IP (default: localhost)" << endl
             << "  -u   user      MQTT user (optional)" << endl
             << "  -P   password  MQTT user password (optional)" << endl
             << "  -T   prefix    MQTT topic prefix (optional)" << endl;
    }

    int ParseIntOption(char option,
                       const char* value,
                       int min = numeric_limits<int>::min(),
                       int max = numeric_limits<int>::max())
    {
        try {
            size_t pos = 0;
            auto res = stoi(value, &pos);
            if (value[pos] == '\0' && res >= min && res <= max) {
                return res;
            }
        } catch (const std::exception&) {
        }
        cout << "Invalid -" << option << " parameter value " << value << endl;
        PrintUsage();
        exit(EXIT_INVALIDARGUMENT);
    }

    void ParseCommadLine(int argc, char* argv[], WBMQTT::TMosquittoMqttConfig& mqttConfig)
    {
        int debugLevel = 0;
        int c;
        while ((c = getopt(argc, argv, "d:h:H:p:u:P:T:")) != -1) {
            switch (c) {
                case 'd':
                    debugLevel = ParseIntOption('d', optarg);
                    break;
                case 'p':
                    mqttConfig.Port = ParseIntOption('p', optarg, 1, 65535);
                    break;
                case 'h':
                case 'H': // backward compatibility
                    mqttConfig.Host = optarg;
                    break;
                case 'T':
                    mqttConfig.Prefix = optarg;
                    break;
                case 'u':
                    mqttConfig.User = optarg;
                    break;
                case 'P':
                    mqttConfig.Password = optarg;
                    break;

                case '?':
                default:
                    PrintUsage();
                    exit(EXIT_INVALIDARGUMENT);
            }
        }

        switch (debugLevel) {
            case 0:
                break;
            case -1:
                Info.SetEnabled(false);
                break;

            case -2:
                WBMQTT::Info.SetEnabled(false);
                break;

            case -3:
                WBMQTT::Info.SetEnabled(false);
                Info.SetEnabled(false);
                break;

            case 1:
                Debug.SetEnabled(true);
                break;

            case 2:
                WBMQTT::Debug.SetEnabled(true);
                break;

            case 3:
                WBMQTT::Debug.SetEnabled(true);
                Debug.SetEnabled(true);
                break;

            default:
                cout << "Invalid -d parameter value " << debugLevel << endl;
                PrintUsage();
                exit(EXIT_INVALIDARGUMENT);
        }

        if (optind < argc) {
            for (int index = optind; index < argc; ++index) {
                cout << "Skipping unknown argument " << argv[index] << endl;
            }
        }
    }

    void PrintStartupInfo(const WBMQTT::TMosquittoMqttConfig& mqttConfig)
    {
        cout << "MQTT broker " << mqttConfig.Host << ':' << mqttConfig.Port << endl;
    }

} // namespace

int main(int argc, char* argv[])
{
    WBMQTT::TMosquittoMqttConfig mqttConfig;
    mqttConfig.Id = APP_NAME;

    ParseCommadLine(argc, argv, mqttConfig);
    PrintStartupInfo(mqttConfig);

    WBMQTT::SetThreadName("wb-logs main");
    WBMQTT::SignalHandling::Handle({SIGINT, SIGTERM});
    WBMQTT::SignalHandling::OnSignals({SIGINT, SIGTERM}, [&] { WBMQTT::SignalHandling::Stop(); });

    /* if handling of signal takes too much time: exit with error */
    WBMQTT::SignalHandling::SetOnTimeout(DRIVER_STOP_TIMEOUT_S, [&] {
        Error.Log() << "Driver takes too long to stop. Exiting.";
        cerr << "Error: DRIVER_STOP_TIMEOUT_S" << endl;
        exit(EXIT_FAILURE);
    });

    try {
        auto mqttClient(WBMQTT::NewMosquittoMqttClient(mqttConfig));
        auto requestsRpcServer(WBMQTT::NewMqttRpcServer(mqttClient, "wb_logs"));
        auto cancelRequestsRpcServer(WBMQTT::NewMqttRpcServer(mqttClient, "wb_logs"));
        // braces added to call TMQTTJournaldGateway destructor immediately after signal received
        {
            TMQTTJournaldGateway gw(mqttClient, requestsRpcServer, cancelRequestsRpcServer);
            mqttClient->Start();
            requestsRpcServer->Start();
            cancelRequestsRpcServer->Start();
            WBMQTT::SignalHandling::Start();
            WBMQTT::SignalHandling::Wait();
        }
        cancelRequestsRpcServer->Stop();
        requestsRpcServer->Stop();
        mqttClient->Stop();
    } catch (const WBMQTT::TMqttAuthException& e) {
        Error.Log() << e.what();
        return EXIT_INVALIDARGUMENT;
    } catch (const std::exception& e) {
        Error.Log() << e.what();
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
