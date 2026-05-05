/**
 * @file captor.h
 * @author your name (you@domain.com)
 * @brief 参考 https://github.com/twam/v4l2grab 学习
 * @version 0.1
 * @date 2026-05-04
 *
 * @copyright Copyright (c) 2026
 *
 */

#pragma once

#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>

#include <sys/stat.h>
#include <linux/videodev2.h>

constexpr auto DEFAULT_DEVICE_NAME = "/dev/video0";
constexpr size_t CAPTOR_BUF_COUNT = 4;

/**
 * @brief 单路摄像头采集
 *
 */
class Captor
{
public:
    enum class MemMode : int
    {
        enNone = 0,

        enRead,
        enMMap,
        enUserPtr,

        enCount,
    };

    class Frame
    {
    public:
        Frame() {};
        Frame(size_t length, bool isAligMem = false);
        ~Frame();

        /**
         * @brief 深拷贝
         *
         * @return Frame
         */
        void deepClone(Frame& target) const;

        // 释放内存
        void freeData();

        // 重新分配
        void reset(size_t length, bool isAligMem = false);

        void setData(uint8_t *data, size_t length, bool isFreeOld = true);
        uint8_t *getData() const { return m_data; }
        size_t getLength() const { return m_length; }
        size_t getIsAligMem() const { return m_isAligMem; }

    private:
        uint8_t *m_data;
        size_t m_length = 0;
        // 分配的内存，起始地址是否与pagesize对齐
        bool m_isAligMem = false;
    };

    // ******* action
    void test();

    // 启动
    bool run();

    /**
     * @brief 队列读取
     *
     * @param outFrame 图片数据帧
     * @return true
     * @return false
     */
    bool popQueue(Frame &outFrame);

    // 关闭采集
    void close();

    // ******* param prop
    const std::string &getErrorMessage() const { return m_errorMsg; }

    void setDeviceName(const std::string &deviceName) { m_deviceName = deviceName; }
    const std::string &getDeviceName() const { return m_deviceName; }

    void setWidth(unsigned int width) { m_width = width; }
    unsigned int getWidth() const { return m_width; }

    void setHeight(unsigned int height) { m_height = height; }
    unsigned int getHeight() const { return m_height; }

    void setFps(unsigned int fps) { m_fps = fps; }
    unsigned int getFps() const { return m_fps; }

private:
    bool init();
    bool setCrop();
    bool startStream();

    bool mmapInit();
    bool userptrInit(size_t size);

    bool closeStream();
    bool unInit();

    bool captureLoop();
    bool frameRead();
    void pushQueue(const Frame &frame);

    // ******* in params
    // 设备
    std::string m_deviceName = DEFAULT_DEVICE_NAME;
    // 宽高
    unsigned int m_width = 640;
    unsigned int m_height = 480;
    // 帧率
    unsigned int m_fps = 30;
    std::mutex m_inParamsMutex;

    // ******** runtime var
    // 设备信息
    struct stat m_stat;
    // 设备文件描述符
    int m_fd = -1;
    // 支持能力
    v4l2_capability m_cap;
    // 裁剪支持范围
    v4l2_cropcap m_cropcap;
    // 裁剪范围设置
    v4l2_crop m_crop;
    // 格式信息
    v4l2_format m_fmt;
    // 流信息 帧设置
    v4l2_streamparm m_frameint;
    // 内存缓存模式
    MemMode m_memMode = MemMode::enMMap;

    // 队列帧 yuv420
    std::queue<Frame> m_frames;
    std::mutex m_framesMutex;
    std::condition_variable m_framesCV;

    // 内核使用缓冲区 yuv420
    std::vector<Frame> m_datas;

    // 采集开关
    std::atomic<bool> m_captureEnable{false};

    std::string m_errorMsg;
};
