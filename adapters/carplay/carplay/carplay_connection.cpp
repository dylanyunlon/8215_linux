#include "carplay_connection.h"
#include "carplayapp.h"
#include <projection/vs_projection_backend.h>
#include <bluetooth/vs_bt.h>
#include <wifi/client/wificlient.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

/** 进程级编排器：工作线程准备连接，消费线程管理视频。锁内不调用 SDK 或通知订阅者。 */
static std::mutex connection_mutex;
static std::condition_variable connection_wake;
static std::thread worker;
static vs_carplay_snapshot_t snapshot = {};
static vs_carplay_region_t region = {};
static std::set<std::string> available;
static unsigned generation, revision;
static bool requested, busy, embedded, accessory_ready;
static CarplayApp *connection_app;
static wifi::IWifiClient *wifi_client;
static wifi::IWifiApManager *ap_manager;

/** 仅消费线程访问。STOPPING 保留 surface，收到 STOPPED 后才释放并允许下一次启动。 */
enum VideoPhase { VIDEO_IDLE, VIDEO_STARTING, VIDEO_RUNNING, VIDEO_STOPPING };
static VideoPhase video_phase = VIDEO_IDLE;
static std::string video_device;
static bool touch_down;

static void publish(vs_carplay_phase_t phase, int error, unsigned token = 0)
{
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        if (token && token != generation)
            return;
        snapshot.phase = phase;
        snapshot.last_error = error;
    }
    fprintf(stderr, "[carplay-connect] phase=%d error=%d\n", (int)phase, error);
    vs_projection_backend_notify();
}

void carplay_connection_wake(const char *device)
{
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        if (device && *device)
            available.insert(device);
        ++revision;
    }
    connection_wake.notify_all();
}

void carplay_connection_accessory_ready(bool ready)
{
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        accessory_ready = ready;
        ++revision;
    }
    fprintf(stderr, "[carplay-connect] accessory_ready=%d\n", ready);
    connection_wake.notify_all();
}

/** Wi-Fi 回调只发出唤醒信号，不在 SDK 回调线程执行连接或操作页面。 */
class ApCallback : public wifi::IWifiApCallBack
{
  public:
    int onIndication(const universal_utils::CMessage &message) override
    {
        if (message.what == wifi::EVT_WIFI_AP_STATE_CHANGED)
            carplay_connection_wake(NULL);
        return wifi::WIFI_OK;
    }
};
static ApCallback ap_callback;

static std::string address_key(const std::string &value)
{
    std::string result;
    for (unsigned char character : value) {
        if (std::isxdigit(character))
            result += (char)std::toupper(character);
    }
    return result;
}

static bool canceled(unsigned token)
{
    std::lock_guard<std::mutex> guard(connection_mutex);
    return token != generation || !requested;
}

/** 初始化失败立即回滚，使下一次点击可以重新获取 AP 服务。仅准备线程调用。 */
static int prepare_ap(void)
{
    if (!wifi_client) {
        wifi_client = wifi::IWifiClient::getWifiClient();
        if (!wifi_client)
            return -ENODEV;
        if (wifi_client->getWifiApManager(&ap_manager) != wifi::WIFI_OK || !ap_manager ||
            wifi_client->registerApCallBack(ap_callback) != wifi::WIFI_OK) {
            wifi::IWifiClient::releaseWifiClient();
            wifi_client = NULL;
            ap_manager = NULL;
            return -EIO;
        }
    }
    wifi::E_WIFI_AP_STATE state;
    if (ap_manager->getWifiApState(state) != wifi::WIFI_OK)
        return -EIO;
    if (state != wifi::WIFI_STATE_AP_ENABLED && state != wifi::WIFI_STATE_AP_ENABLING &&
        ap_manager->setWifiApEnable(true) != wifi::WIFI_OK)
        return -EIO;
    return 0;
}

/** 准备线程借用 accessory；仅清理本次启动的扫描，并恢复被本次修改的可发现状态。 */
struct DiscoverySession
{
    vendor::autochips::carlink::IAccessoryInfo *accessory;
    AccessoryBluetoothScanMode previous_mode = AccessoryBluetoothScanMode::ACCESSORY_SCAN_MODE_NONE;
    bool mode_changed = false;
    bool started = false;

    explicit DiscoverySession(vendor::autochips::carlink::IAccessoryInfo *value) : accessory(value) {}

    int start()
    {
        if (accessory->getScanMode(previous_mode) != ACCESSORY_OK)
            return -EIO;
        AccessoryBluetoothScanMode mode =
            AccessoryBluetoothScanMode::ACCESSORY_SCAN_MODE_CONNECTABLE_DISCOVERABLE;
        if (previous_mode != mode) {
            if (accessory->setScanMode(mode) != ACCESSORY_OK)
                return -EIO;
            mode_changed = true;
        }
        if (!accessory->isDiscovering()) {
            if (accessory->startDiscovery() != ACCESSORY_OK)
                return -EIO;
            started = true;
        }
        fprintf(stderr, "[carplay-connect] discovery started owned=%d\n", started);
        return 0;
    }

    ~DiscoverySession()
    {
        if (started && accessory->cancelDiscovery() != ACCESSORY_OK)
            fprintf(stderr, "[carplay-connect] cancel discovery failed\n");
        if (mode_changed && accessory->setScanMode(previous_mode) != ACCESSORY_OK)
            fprintf(stderr, "[carplay-connect] restore scan mode failed\n");
    }
};

/** AP、GAP 注册、使能及发现回调驱动等待；45 秒只作失败截止时间，不周期读取状态。 */
static int prepare_and_connect(unsigned token, const std::string &phone, vs_carplay_region_t target)
{
    CarplayApp *app = carplayapp_get_instance();
    if (!app || !app->carplay_manager || !app->accessory_info)
        return -ENODEV;
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        connection_app = app;
    }
    if (canceled(token))
        return -ECANCELED;
    int result = prepare_ap();
    if (result != 0)
        return result;
    if (!carplayapp_is_connected(app) &&
        app->carplay_manager->setVideoResolution(target.width, target.height) !=
            CarplayStatus::CARPLAY_OK)
        return -EINVAL;
    CarplayEnableState state;
    if (app->carplay_manager->getEnableState(state) != CarplayStatus::CARPLAY_OK)
        return -EIO;
    if (state == CarplayEnableState::STATE_OFF &&
        app->carplay_manager->enable() != CarplayStatus::CARPLAY_OK)
        return -EIO;
    if (state == CarplayEnableState::STATE_TURNING_OFF)
        return -EBUSY;

    // 进入 Launcher 前可能已经连上。通过既有事件队列交给消费线程建视频，不在工作线程建 surface。
    std::vector<CarplayDevice> connected;
    app->carplay_manager->getConnectedDevices(connected);
    if (!connected.empty()) {
        auto match =
            std::find_if(connected.begin(), connected.end(), [&phone](CarplayDevice &device) {
                return address_key(device.getDeviceId()) == phone ||
                       address_key(device.getBluetoothTransportID()) == phone;
            });
        if (match == connected.end())
            return -EBUSY;
        CpEvent event = {};
        event.type = CP_EVENT_CONNECTION_STATE_CHANGED;
        event.value = (int)CarplayConnectionState::CONNECTION_STATE_CONNECTED;
        std::snprintf(event.device_id, sizeof(event.device_id), "%s", match->getDeviceId().c_str());
        return cp_event_post(&event) ? 0 : -EAGAIN;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    bool submitted = false;
    bool discovery_requested = false;
    DiscoverySession discovery(app->accessory_info);
    for (;;) {
        unsigned observed;
        bool ready;
        std::set<std::string> candidates;
        {
            std::lock_guard<std::mutex> guard(connection_mutex);
            if (token != generation || !requested)
                return -ECANCELED;
            observed = revision;
            ready = accessory_ready;
            candidates = available;
            if (snapshot.connected)
                return 0;
        }
        wifi::E_WIFI_AP_STATE ap_state;
        if (ap_manager->getWifiApState(ap_state) != wifi::WIFI_OK)
            return -EIO;
        if (!submitted && ready && ap_state == wifi::WIFI_STATE_AP_ENABLED &&
            carplayapp_is_enabled(app)) {
            std::vector<CarplayDevice> bonded;
            app->carplay_manager->getBondedDevices(bonded);
            for (auto &device : bonded)
                candidates.insert(device.getDeviceId());
            for (const auto &id : candidates) {
                CarplayDevice device(id);
                if (address_key(id) != phone &&
                    address_key(device.getBluetoothTransportID()) != phone)
                    continue;
                if (canceled(token))
                    return -ECANCELED;
                if (app->carplay_manager->connect(
                        id, vendor::autochips::carplay::CarplayTransport::TRANSPORT_NONE) !=
                    CarplayStatus::CARPLAY_OK)
                    return -EIO;
                submitted = true;
                fprintf(stderr, "[carplay-connect] matched phone, connect submitted\n");
                publish(VS_CARPLAY_CONNECTING, 0, token);
                break;
            }
            if (!submitted && !discovery_requested) {
                if (canceled(token))
                    return -ECANCELED;
                result = discovery.start();
                if (result != 0) {
                    fprintf(stderr, "[carplay-connect] start discovery failed error=%d\n", result);
                    return result;
                }
                discovery_requested = true;
            }
        }
        std::unique_lock<std::mutex> guard(connection_mutex);
        if (!connection_wake.wait_until(guard, deadline, [token, observed] {
                return token != generation || !requested || revision != observed;
            }))
            return -ETIMEDOUT;
    }
}

int carplay_connection_start(void)
{
    vs_bt_snapshot_t bluetooth = {};
    if (vs_bt_get_snapshot(&bluetooth) != 0 || !bluetooth.phone_connected ||
        !bluetooth.connected_address[0])
        return -ENOTCONN;
    unsigned token;
    vs_carplay_region_t target;
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        if (busy)
            return -EINPROGRESS;
        if (!embedded || region.width <= 0 || region.height <= 0)
            return -EINVAL;
        requested = true;
        busy = true;
        token = ++generation;
        target = region;
    }
    if (worker.joinable())
        worker.join();
    publish(VS_CARPLAY_PREPARING, 0);
    try {
        worker = std::thread([token, target, bluetooth] {
            const int result =
                prepare_and_connect(token, address_key(bluetooth.connected_address), target);
            bool current;
            {
                std::lock_guard<std::mutex> guard(connection_mutex);
                current = token == generation;
                busy = false;
                if (current && result != 0)
                    requested = false;
            }
            if (current && result != 0 && result != -ECANCELED)
                publish(VS_CARPLAY_FAILED, result, token);
        });
    } catch (...) {
        {
            std::lock_guard<std::mutex> guard(connection_mutex);
            busy = false;
            requested = false;
        }
        publish(VS_CARPLAY_FAILED, -EAGAIN);
        return -EAGAIN;
    }
    return 0;
}

int carplay_connection_snapshot(vs_carplay_snapshot_t *out)
{
    if (!out)
        return -EINVAL;
    std::lock_guard<std::mutex> guard(connection_mutex);
    *out = snapshot;
    return 0;
}

int carplay_connection_region(const vs_carplay_region_t *value)
{
    if (!value || value->width <= 0 || value->height <= 0)
        return -EINVAL;
    std::lock_guard<std::mutex> guard(connection_mutex);
    if (busy || snapshot.visible || video_phase != VIDEO_IDLE)
        return -EBUSY;
    region = *value;
    embedded = true;
    return 0;
}

/** 等 STOPPED 再释放，避免解码器仍向已释放的 surface 写帧。消费线程调用。 */
static int stop_surface(CarplayApp *app)
{
    if (!app || !app->surface)
        return 0;
    if (touch_down) {
        carplayapp_on_ui_touched(app, false, 0, 0);
        touch_down = false;
    }
    IAtcSurface_hide(app->surface);
    if (video_phase == VIDEO_STOPPING || video_phase == VIDEO_IDLE)
        return 0;
    video_phase = VIDEO_STOPPING;
    return app->carplay_manager->stopVideo(video_device, CarplayScreenIndex::SCREEN_INDEX_MAIN,
                                           true) == CarplayStatus::CARPLAY_OK
               ? 0
               : -EIO;
}

/** surface 仅由消费线程操作，视频实际 STARTED 后才显示，防止未初始化帧闪现。 */
static int show_surface(CarplayApp *app)
{
    vs_carplay_region_t target;
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        if (!requested || !snapshot.connected)
            return -ENOTCONN;
        target = region;
    }
    if (carplayapp_is_show_limit(app))
        return -EACCES;
    if (video_phase != VIDEO_IDLE)
        return 0;
    if (video_device.empty())
        return -ENOTCONN;
    // 已连接的会话也采用当前区域分辨率，不能沿用旧全屏坐标发送触摸。
    if (app->carplay_manager->setVideoResolution(target.width, target.height) !=
        CarplayStatus::CARPLAY_OK)
        return -EINVAL;
    app->screen_width = target.width;
    app->screen_height = target.height;
    app->surface = atc_createsurface(ATCSURF_TYPE_DEFAULT, target.width, target.height,
                                     ATC_PIX_FMT_NV12M_PRIVATE1);
    if (!app->surface)
        return -ENOMEM;
    IAtcSurface_hide(app->surface);
    if (IAtcSurface_setWindow(app->surface, target.x, target.y, target.width, target.height) < 0 ||
        IAtcSurface_setLayerZOrder(app->surface, 3) < 0) {
        carplayapp_release_surface(app);
        return -EIO;
    }
    video_phase = VIDEO_STARTING;
    if (app->carplay_manager->startVideo(video_device, CarplayScreenIndex::SCREEN_INDEX_MAIN,
                                         app->surface) != CarplayStatus::CARPLAY_OK) {
        video_phase = VIDEO_IDLE;
        carplayapp_release_surface(app);
        return -EIO;
    }
    fprintf(stderr, "[carplay-video] region=%d,%d %dx%d\n", target.x, target.y, target.width,
            target.height);
    return 0;
}

int carplay_connection_visible(bool visible)
{
    CarplayApp *app;
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        app = connection_app;
        if (visible && (!app || !snapshot.connected))
            return -ENOTCONN;
        requested = visible;
        if (!visible) {
            ++generation;
            snapshot.visible = false;
            snapshot.video_ready = false;
            if (snapshot.phase == VS_CARPLAY_PREPARING || snapshot.phase == VS_CARPLAY_CONNECTING)
                snapshot.phase = VS_CARPLAY_IDLE;
        }
    }
    connection_wake.notify_all();
    const int result = visible ? show_surface(app) : stop_surface(app);
    if (visible && result == 0)
        carplayapp_request_ui(app);
    if (result != 0) {
        {
            std::lock_guard<std::mutex> guard(connection_mutex);
            requested = false;
        }
        publish(VS_CARPLAY_FAILED, result);
    }
    vs_projection_backend_notify();
    return result;
}

int carplay_connection_touch(bool pressed, int x, int y)
{
    vs_carplay_region_t target;
    CarplayApp *app;
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        if (!snapshot.visible)
            return -ENOTCONN;
        target = region;
        app = connection_app;
    }
    if (!app)
        return -ENODEV;
    if (pressed && (x < target.x || y < target.y || x >= target.x + target.width ||
                    y >= target.y + target.height))
        return -ERANGE;
    const int local_x = std::max(0, std::min(target.width - 1, x - target.x));
    const int local_y = std::max(0, std::min(target.height - 1, y - target.y));
    carplayapp_on_ui_touched(app, pressed, local_x, local_y);
    touch_down = pressed;
    return 0;
}

bool carplay_connection_event(CarplayApp *app, const CpEvent *event)
{
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        if (!embedded)
            return false;
        connection_app = app;
    }
    if (event->type == CP_EVENT_CONNECTION_STATE_CHANGED) {
        std::vector<CarplayDevice> devices;
        app->carplay_manager->getConnectedDevices(devices);
        const bool connected = !devices.empty();
        const bool allowed = !carplayapp_is_show_limit(app);
        const bool calling = carplayapp_has_connected_call(app);
        {
            std::lock_guard<std::mutex> guard(connection_mutex);
            snapshot.connected = connected;
            snapshot.display_allowed = allowed;
            snapshot.call_active = calling;
            if (!connected) {
                snapshot.visible = false;
                snapshot.video_ready = false;
                snapshot.phase = VS_CARPLAY_IDLE;
            }
        }
        if (connected) {
            video_device = devices[0].getDeviceId();
            int result = show_surface(app);
            if (result == 0) {
                publish(VS_CARPLAY_CONNECTED, 0);
                carplayapp_request_ui(app);
            } else if (result != -ENOTCONN) {
                publish(VS_CARPLAY_FAILED, result);
            }
        } else {
            video_phase = VIDEO_IDLE;
            touch_down = false;
            video_device.clear();
            carplayapp_release_surface(app);
        }
    } else if (event->type == CP_EVENT_STREAM_STATE_CHANGED) {
        if (!video_device.empty() && video_device != event->device_id)
            return true;
        const bool started = event->value2 == (int)CarplayStreamState::STREAM_STATE_STARTED;
        bool wanted;
        {
            std::lock_guard<std::mutex> guard(connection_mutex);
            wanted = requested;
        }
        if (started) {
            if (wanted && video_phase != VIDEO_STOPPING && app->surface) {
                if (IAtcSurface_show(app->surface) < 0) {
                    (void)carplay_connection_visible(false);
                    publish(VS_CARPLAY_FAILED, -EIO);
                    return true;
                }
                video_phase = VIDEO_RUNNING;
                std::lock_guard<std::mutex> guard(connection_mutex);
                snapshot.video_ready = true;
                snapshot.visible = true;
            } else {
                (void)stop_surface(app);
            }
        } else {
            const bool reopen = wanted && video_phase == VIDEO_STOPPING;
            video_phase = VIDEO_IDLE;
            carplayapp_release_surface(app);
            {
                std::lock_guard<std::mutex> guard(connection_mutex);
                snapshot.video_ready = false;
                snapshot.visible = false;
            }
            if (reopen) {
                const int result = show_surface(app);
                if (result != 0)
                    publish(VS_CARPLAY_FAILED, result);
            }
        }
    } else if (event->type == CP_EVENT_REQUEST_ACCESSORY_UI ||
               event->type == CP_EVENT_SERVICE_DIED) {
        (void)carplay_connection_visible(false);
        if (event->type == CP_EVENT_SERVICE_DIED) {
            video_phase = VIDEO_IDLE;
            carplayapp_release_surface(app);
            {
                std::lock_guard<std::mutex> guard(connection_mutex);
                snapshot.connected = false;
            }
            publish(VS_CARPLAY_FAILED, -ENODEV);
        }
    } else if (event->type == CP_EVENT_CONNECTION_FAIL_REASON) {
        (void)carplay_connection_visible(false);
        publish(VS_CARPLAY_FAILED, -ECONNREFUSED);
    }
    carplay_connection_wake(NULL);
    vs_projection_backend_notify();
    return event->type == CP_EVENT_STREAM_STATE_CHANGED ||
           event->type == CP_EVENT_CONNECTION_STATE_CHANGED ||
           event->type == CP_EVENT_CONNECTION_FAIL_REASON ||
           event->type == CP_EVENT_CALLBACK_REGISTERED ||
           event->type == CP_EVENT_REQUEST_ACCESSORY_UI || event->type == CP_EVENT_SERVICE_DIED;
}

void carplay_connection_shutdown(void)
{
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        requested = false;
        ++generation;
    }
    connection_wake.notify_all();
    if (worker.joinable())
        worker.join();
    (void)stop_surface(connection_app);
    {
        std::lock_guard<std::mutex> guard(connection_mutex);
        connection_app = NULL;
        accessory_ready = false;
        snapshot = {};
    }
    if (wifi_client) {
        wifi_client->deregisterApCallBack(ap_callback);
        wifi::IWifiClient::releaseWifiClient();
        wifi_client = NULL;
        ap_manager = NULL;
    }
}
