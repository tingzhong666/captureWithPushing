#include <iostream>
#include <cstring>
#include <algorithm>
#include <cassert>

#include <fcntl.h>
#include <sys/mman.h>
#include <libv4l2.h>

#include "captor.h"

constexpr auto PROMPT_MEMORY_MODEL_ERROR = "MemMode 读取模式设置错误";

#define LOG_CONDITION(condition, msg)                                       \
    {                                                                       \
        fprintf(stderr, "%s errno: %d, %s\n", msg, errno, strerror(errno)); \
        assert(condition);                                                  \
        /*__FILE__ + ":" + __LINE__ + " " + __func__;\*/                    \
    }

// v4l2_field 枚举理解
void v4l2_fieldComment()
{
    // enum v4l2_field {
    //  随意
    // 	V4L2_FIELD_ANY           = 0, /* driver can choose from none,
    // 					 top, bottom, interlaced
    // 					 depending on whatever it thinks
    // 					 is approximate ... */

    //  逐行 完整的模式 现代摄像头直接用这个吧
    // 	V4L2_FIELD_NONE          = 1, /* this device has no fields ... */

    //  *********** 隔行
    //              - 顶场表示所有奇数行 底场所有偶数行
    //              - 隔行是先扫描所有奇数行后，再扫描偶数行
    //              - 所以，底场的数据，会比顶场的数据，在时间上慢一个极小的时间

    //  只传顶场 多个buffer顺序eg: [顶场][顶场][顶场][顶场]
    // 	V4L2_FIELD_TOP           = 2, /* top field only */

    //  只传底场 多个buffer顺序eg: [底场][底场][底场][底场]
    // 	V4L2_FIELD_BOTTOM        = 3, /* bottom field only */

    //  顶场与底场在一个buffer 单个buffer中的行传输顺序由驱动决定
    // 	V4L2_FIELD_INTERLACED    = 4, /* both fields interlaced */

    //  顶场与底场在一个buffer 单个buffer中的行顺序，前一半全是顶场，后一半全是底场 eg: 1357 2468
    // 	V4L2_FIELD_SEQ_TB        = 5, /* both fields sequential into one
    // 					 buffer, top-bottom order */
    //  顶场与底场在一个buffer 单个buffer中的行顺序，前一半全是底场，后一半全是顶场 eg: 2468 1357
    // 	V4L2_FIELD_SEQ_BT        = 6, /* same as above + bottom-top order */

    //  顶场与底场各自单独buffer，交替顺序 多个buffer顺序eg: [顶场][底场][顶场][底场]
    // 	V4L2_FIELD_ALTERNATE     = 7, /* both fields alternating into
    // 					 separate buffers */

    //  顶场与底场在一个buffer，交替顺序，奇数行在前 单个buffer中的行顺序eg：12345678
    // 	V4L2_FIELD_INTERLACED_TB = 8, /* both fields interlaced, top field
    // 					 first and the top field is
    // 					 transmitted first */
    //  顶场与底场在一个buffer，交替顺序，奇数行在前 单个buffer中的行顺序eg：12345678
    //                                             但是传输时，是底场先传输
    //                                             这个谁先传输，应该是一些老硬件需要注意，现在没这么麻烦吧
    // 	V4L2_FIELD_INTERLACED_BT = 9, /* both fields interlaced, top field
    // 					 first and the bottom field is
    // 					 transmitted first */
    // };
}

/**
 * @brief EINTR信号打断时，一直重试
 *
 * @param fd
 * @param req
 * @param argp
 * @return int
 */
static int xioctl(int fd, int req, void *argp)
{
    int r;
    do
    {
        r = v4l2_ioctl(fd, req, argp);
    } while (r == -1 && errno == EINTR);

    return r;
}

/**
 * @brief EINTR信号打断时，一直重试
 *
 * __readfds __writefds __exceptfds 这3集合独立
 * 比如 __exceptfds 的出参，仅限于 __exceptfds 的入参中的fd
 *
 * @param __nfds 监视的fd范围上限，是开区间，所以一般传参是 fd + 1
 * @param[in,out] __readfds 监视哪些fd可读 没有可NULL;传出的是哪些fd有数据可读
 * @param[in,out] __writefds 监视哪些fd可写 没有可NULL;传出的是哪些fd发送缓冲区有空间，可以进行写数据
 * @param[in,out] __exceptfds 监视哪些fs有异常 没有可NULL;传出的是哪些fd有异常
 * @param[in,out] __timeout 等待超时时间 NULL时，一直等;传出的是超时的剩余时间
 * @return 0 表示超时
 * @return int
 */
static int xselect(int __nfds, fd_set *__restrict __readfds,
                   fd_set *__restrict __writefds,
                   fd_set *__restrict __exceptfds,
                   struct timeval *__restrict __timeout)
{
    int r;
    do
    {
        r = select(__nfds, __readfds, __writefds, __exceptfds, __timeout);
    } while (r == -1 && errno == EINTR);

    return r;
}

void Captor::test()
{
    std::cout << "Captor test\n";
}

bool Captor::run()
{
    if (!init())
        return false;
    if (!startStream())
        return false;
    if (!captureLoop())
        return false;
    if (!closeStream())
        return false;
    if (!unInit())
        return false;

    return true;
}

bool Captor::popQueue(Frame &outFrame)
{
    std::unique_lock<std::mutex> lock(m_framesMutex);
    // 有通知也不能省判断，因为存在虚假唤醒
    m_framesCV.wait(lock, [&]
                    { return !m_frames.empty(); });
    m_frames.front().deepClone(outFrame);
    m_frames.pop();
    return true;
}

void Captor::close()
{
    m_captureEnable = false;
}

bool Captor::init()
{
    //**** fd
    // 获取设备信息
    if (stat(m_deviceName.c_str(), &m_stat) == -1)
    {
        m_errorMsg = "无法识别 " + m_deviceName + " " + strerror(errno);
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    // 是否是字符设备 设备文件的类型，摄像头键鼠之类的属于字符设备
    if (!S_ISCHR(m_stat.st_mode))
    {
        m_errorMsg = m_deviceName + " 不是设备 " + strerror(errno);
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    // 打开设备 读写模式 | 非阻塞模式 文件权限(这里不是创建，所以传0)
    m_fd = v4l2_open(m_deviceName.c_str(), O_RDWR | O_NONBLOCK, 0);

    if (m_fd == -1)
    {
        m_errorMsg = m_deviceName + " 无法打开 " + strerror(errno);
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    //**** 采集设置
    // 查询支持功能 这是v4l2的API，查询的是视频相关的支持能力
    if (xioctl(m_fd, VIDIOC_QUERYCAP, &m_cap) == -1)
    {
        if (errno == EINVAL)
        {
            m_errorMsg = m_deviceName + " 不是v2l4设备 " + strerror(errno);
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        else
        {
            m_errorMsg = m_deviceName + " v2l4查询功能失败 " + strerror(errno);
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
    }

    // 是否有采集功能
    if (!(m_cap.capabilities & V4L2_CAP_VIDEO_CAPTURE))
    {
        m_errorMsg = m_deviceName + " 不是v2l4设备";
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    // 读取模式 功能支持判断
    switch (m_memMode)
    {
    case MemMode::enRead:
    {
        // 是否支持IO读写功能
        if (!(m_cap.capabilities & V4L2_CAP_READWRITE))
        {
            m_errorMsg = m_deviceName + " 不支持IO读写";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
    }
    case MemMode::enMMap:
    case MemMode::enUserPtr:
    {
        // 是否有IO流功能
        if (!(m_cap.capabilities & V4L2_CAP_STREAMING))
        {
            m_errorMsg = m_deviceName + " 不支持io流";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
    }
    case MemMode::enNone:
    case MemMode::enCount:
    default:
    {
        m_errorMsg = PROMPT_MEMORY_MODEL_ERROR;
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
        break;
    }
    }

    // 采集范围信息获取 并用默认值 重置一下采集范围 如果不支持重置也不影响，忽略
    setCrop();

    // 采集格式
    m_fmt = {};

    m_fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    m_fmt.fmt.pix.width = getWidth();
    m_fmt.fmt.pix.height = getHeight();
    // 扫描方式 隔行扫描
    m_fmt.fmt.pix.field = V4L2_FIELD_NONE;
    v4l2_fieldComment(); // <<< 枚举理解
    // 图片格式
    m_fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUV420;

    // 这里不是强制设置，是建议设置，设备可能会参考传入的设置，修改一些配置
    if (xioctl(m_fd, VIDIOC_S_FMT, &m_fmt) == -1)
    {
        m_errorMsg = "VIDIOC_S_FMT 采集格式设置失败";
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    // 回传 宽高修改
    if (m_fmt.fmt.pix.width != getWidth())
    {
        setWidth(m_fmt.fmt.pix.width);
    }
    if (m_fmt.fmt.pix.height != getHeight())
    {
        setHeight(m_fmt.fmt.pix.height);
    }

    // 帧数设置
    if (m_fps < -1)
    {
        m_fps = 30;
    }
    m_frameint = {};

    // 帧数设置是分数形式的，这里 numerator / denominator
    m_frameint.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    m_frameint.parm.capture.timeperframe.numerator = 1;
    m_frameint.parm.capture.timeperframe.denominator = m_fps;
    if (xioctl(m_fd, VIDIOC_S_PARM, &m_frameint) == -1)
    {
        m_errorMsg = "VIDIOC_S_PARM 帧数设置失败";
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    // 可能存在，驱动设置的值偏小 所以手动设置一下 并大一点 理论YUV420每像素1.5 这里X2
    auto bytesperline = m_fmt.fmt.pix.width * 2;
    if (m_fmt.fmt.pix.bytesperline < bytesperline)
    {
        m_fmt.fmt.pix.bytesperline = bytesperline;
    }
    auto sizeimage = bytesperline * m_fmt.fmt.pix.height;
    if (m_fmt.fmt.pix.sizeimage < sizeimage)
    {
        m_fmt.fmt.pix.sizeimage = sizeimage;
    }

    // IO读取设置
    m_datas.resize(CAPTOR_BUF_COUNT, {});
    auto isMemOut = std::all_of(m_datas.begin(), m_datas.end(), [&](const Frame &frame)
                                { return frame.getData(); });
    if (isMemOut)
    {
        m_errorMsg = "内存不足";
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }

    // 约定使用的内存方式
    switch (m_memMode)
    {
    case MemMode::enRead:
    {
        break;
    }
    case MemMode::enMMap:
    {
        if (!mmapInit())
        {
            return false;
        }
        break;
    }
    case MemMode::enUserPtr:
    {
        if (!userptrInit(sizeimage))
        {
            return false;
        }
        break;
    }
    case MemMode::enNone:
    case MemMode::enCount:
    default:
    {
        m_errorMsg = PROMPT_MEMORY_MODEL_ERROR;
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
        break;
    }
    }

    return true;
}

bool Captor::setCrop()
{
    m_cropcap = {};

    if (xioctl(m_fd, VIDIOC_CROPCAP, &m_cropcap) == -1)
    {
        return false;
    }

    m_crop.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    m_crop.c = m_cropcap.defrect;

    if (xioctl(m_fd, VIDIOC_S_CROP, &m_crop) == -1)
    {
        switch (errno)
        {
        case EINVAL:
            // todo... 忽略
            break;
        default:
            // todo... 忽略
            break;
        }
        return false;
    }

    return true;
}

bool Captor::startStream()
{
    auto type = v4l2_buf_type::V4L2_BUF_TYPE_VIDEO_CAPTURE;
    switch (m_memMode)
    {
    case MemMode::enRead:
    {
        break;
    }
    case MemMode::enMMap:
    {
        // 内存交给交给系统
        for (size_t i = 0, count = m_datas.size(); i < count; i++)
        {
            auto &frame = m_datas[i];
            v4l2_buffer buf;
            buf.type = type;
            buf.memory = v4l2_memory::V4L2_MEMORY_MMAP;
            buf.index = i;

            if (xioctl(m_fd, VIDIOC_QBUF, &buf) == -1)
            {
                m_errorMsg = "内存交给系统失败";
                LOG_CONDITION(false, m_errorMsg.c_str());
                return false;
            }
        }

        // 开启io流
        if (xioctl(m_fd, VIDIOC_STREAMON, &type) == -1)
        {
            m_errorMsg = "采集IO流开启失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
    }
    case MemMode::enUserPtr:
    {
        // 内存交给交给系统
        for (size_t i = 0, count = m_datas.size(); i < count; i++)
        {
            auto &frame = m_datas[i];
            v4l2_buffer buf;
            buf.type = type;
            buf.memory = v4l2_memory::V4L2_MEMORY_USERPTR;
            buf.index = i;
            buf.m.userptr = (unsigned long)frame.getData();
            buf.length = frame.getLength();

            if (xioctl(m_fd, VIDIOC_QBUF, &buf) == -1)
            {
                m_errorMsg = "内存交给系统失败";
                LOG_CONDITION(false, m_errorMsg.c_str());
                return false;
            }
        }

        // 开启io流
        if (xioctl(m_fd, VIDIOC_STREAMON, &type) == -1)
        {
            m_errorMsg = "采集IO流开启失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
        break;
    }
    case MemMode::enNone:
    case MemMode::enCount:
    default:
    {
        m_errorMsg = PROMPT_MEMORY_MODEL_ERROR;
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
        break;
    }
    }

    return true;
}

bool Captor::closeStream()
{
    switch (m_memMode)
    {
    case MemMode::enRead:
    {
        break;
    }
    case MemMode::enMMap:
    case MemMode::enUserPtr:
    {
        auto type = v4l2_buf_type::V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (xioctl(m_fd, VIDIOC_STREAMOFF, &type) == -1)
        {
            m_errorMsg = "关闭io流式失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
    }
    case MemMode::enNone:
    case MemMode::enCount:
    default:
    {
        m_errorMsg = PROMPT_MEMORY_MODEL_ERROR;
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
        break;
    }
    }

    return true;
}

bool Captor::unInit()
{
    // 释放数据帧缓冲区
    switch (m_memMode)
    {
    case MemMode::enMMap:
    {
        for (auto &frame : m_datas)
        {
            if (v4l2_munmap(frame.getData(), frame.getLength()) == -1)
            {
                m_errorMsg = "mmap 取消内存地址映射失败";
                LOG_CONDITION(false, m_errorMsg.c_str());
                return false;
            }
            // 取消映射后，系统会释放。这里置空，防止析构时二次释放
            frame.setData(nullptr, 0, false);
        }

        break;
    }
    case MemMode::enRead:
    case MemMode::enUserPtr:
    {
        break;
    }
    case MemMode::enNone:
    case MemMode::enCount:
    default:
    {
        m_errorMsg = PROMPT_MEMORY_MODEL_ERROR;
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
        break;
    }
    }
    m_datas.clear();

    // 关闭设备
    if (v4l2_close(m_fd) == -1)
    {
        m_errorMsg = "关闭设备失败";
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }
    m_fd = -1;

    return true;
}

bool Captor::captureLoop()
{
    m_captureEnable = true;
    while (m_captureEnable)
    {
        fd_set fds;
        timeval tv;
        tv.tv_sec = 1;
        tv.tv_usec = 0;

        // fds的操作，只能通过宏
        FD_ZERO(&fds);
        FD_SET(m_fd, &fds);

        auto r = xselect(m_fd + 1, &fds, NULL, NULL, &tv);
        if (r == 0)
        {
            m_errorMsg = "select 采集超时";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        if (r == -1)
        {
            m_errorMsg = "select 采集失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }

        if (!frameRead())
            return false;
    }

    return true;
}

bool Captor::frameRead()
{
    v4l2_buffer buf;
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    switch (m_memMode)
    {
    case MemMode::enRead:
    {
        // 直接读
        if (v4l2_read(m_fd, m_datas[0].getData(), m_datas[0].getLength()) == -1)
        {
            switch (errno)
            {
            case EAGAIN:
                // IO还未准备好。下次再读就是
                return true;
                break;
            case EIO:
                // 临时故障，可忽略，也可中断处理
            default:
                m_errorMsg = "read 采集失败";
                LOG_CONDITION(false, m_errorMsg.c_str());
                return false;
            }
        }

        timespec ts;
        timeval tv;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        tv.tv_sec = ts.tv_sec;
        tv.tv_usec = ts.tv_nsec * 0.001;

        pushQueue(m_datas[0]);
        break;
    }
    case MemMode::enMMap:
    {
        buf.memory = v4l2_memory::V4L2_MEMORY_MMAP;

        // 取出buffer
        if (xioctl(m_fd, VIDIOC_DQBUF, &buf) == -1)
        {

            switch (errno)
            {
            case EAGAIN:
                // IO还未准备好。下次再读就是
                return true;
                break;
            case EIO:
                // 临时故障，可忽略，也可中断处理
            default:
                m_errorMsg = "VIDIOC_DQBUF mmap buffer取出失败。采集失败";
                LOG_CONDITION(false, m_errorMsg.c_str());
                return false;
            }
        }

        LOG_CONDITION(buf.index < m_datas.size(), "");

        pushQueue(m_datas[buf.index]);

        // 归还buffer
        if (xioctl(m_fd, VIDIOC_QBUF, &buf) == -1)
        {
            m_errorMsg = "VIDIOC_QBUF mmap buffer归还失败。采集失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
    }
    case MemMode::enUserPtr:
    {
        buf.memory = v4l2_memory::V4L2_MEMORY_USERPTR;

        // 取出buffer
        if (xioctl(m_fd, VIDIOC_DQBUF, &buf) == -1)
        {

            switch (errno)
            {
            case EAGAIN:
                // IO还未准备好。下次再读就是
                return true;
                break;
            case EIO:
                // 临时故障，可忽略，也可中断处理
            default:
                m_errorMsg = "VIDIOC_DQBUF userPtr buffer取出失败。采集失败";
                LOG_CONDITION(false, m_errorMsg.c_str());
                return false;
            }
        }

        LOG_CONDITION(buf.index < m_datas.size(), "");

        // userPtr 下，index需要自己计算
        auto it = std::find_if(m_datas.begin(), m_datas.end(), [&buf](const Frame &frame)
                               { 
                                auto lengthEq = frame.getLength() == buf.length;
                                auto userptrEq = (unsigned long)frame.getData() == buf.m.userptr;
                                return  lengthEq && userptrEq; });
        if (it == m_datas.end())
        {
            m_errorMsg = "VIDIOC_DQBUF userPtr buffer查询失败。采集失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
        }

        pushQueue(*it);

        // 归还buffer
        if (xioctl(m_fd, VIDIOC_QBUF, &buf) == -1)
        {
            m_errorMsg = "VIDIOC_QBUF userPtr buffer归还失败。采集失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
        break;
    }
    case MemMode::enNone:
    case MemMode::enCount:
    default:
    {
        m_errorMsg = PROMPT_MEMORY_MODEL_ERROR;
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
        break;
    }
    }

    return true;
}

void Captor::pushQueue(const Frame &frame)
{
    {
        std::lock_guard<std::mutex> lock(m_framesMutex);
        m_frames.push({});
        frame.deepClone(m_frames.back());
    }
    m_framesCV.notify_one();
}

bool Captor::mmapInit()
{
    v4l2_requestbuffers req;
    req.type = v4l2_buf_type::V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.count = CAPTOR_BUF_COUNT;
    req.memory = V4L2_MEMORY_MMAP;

    // 约定内存方式 为 mmap 通过系统分配，然后映射地址过来
    if (xioctl(m_fd, VIDIOC_REQBUFS, &req) == -1)
    {
        if (errno == EINVAL)
        {
            m_errorMsg = "不支持 mmap";
            LOG_CONDITION(false, m_errorMsg.c_str());
        }
        else
        {
            m_errorMsg = "mmap 内核申请内存失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
        }
        return false;
    }

    // 流式读取，至少也要有2个buffer
    if (req.count < 2)
    {
        m_errorMsg = "内存不足";
        LOG_CONDITION(false, m_errorMsg.c_str());
        return false;
    }
    m_datas.resize(req.count);

    for (size_t i = 0; i < req.count; i++)
    {
        v4l2_buffer buf;
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.index = i;

        // 查询申请到的内存信息
        if (xioctl(m_fd, VIDIOC_QUERYBUF, &buf) == -1)
        {
            m_errorMsg = "内核申请的内存查询失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }

        // 映射内存地址
        m_datas[i].freeData();
        // NULL 映射到那个地址，空让系统决定，如果传值的话，返回的也是这个地址
        // buf.length 映射大小长度
        // PROT_READ | PROT_WRITE 权限，可读可写
        // MAP_SHARED 共享映射，修改对内核可见。
        // m_fd 哪个文件/设备
        // buf.m.offset 从设备的哪个偏移开始映射
        auto mmapP = (uint8_t *)v4l2_mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, buf.m.offset);
        m_datas[i].setData(mmapP, buf.length);

        if (MAP_FAILED == mmapP)
        {
            m_errorMsg = "内存映射失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
            return false;
        }
    }

    return true;
}

bool Captor::userptrInit(size_t size)
{
    v4l2_requestbuffers req;

    // 改为大小与分页大小对齐，既为分页大小的倍数
    // mmap 与 read 方式，由内核计算的, userptr 就需要自己处理
    auto pageSize = getpagesize();
    // 加一个分页，然后去掉余数，就是分页大小的倍数
    // 前者减1，是为避免size刚好是分页倍数的情况
    size = (size + pageSize - 1) & ~(pageSize - 1);

    req.count = CAPTOR_BUF_COUNT;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_USERPTR;

    // 约定内存方式 为 userptr 通过自己分配
    if (xioctl(m_fd, VIDIOC_REQBUFS, &req) == -1)
    {
        if (errno = EINVAL)
        {
            m_errorMsg = "设备不支持 userptr";
            LOG_CONDITION(false, m_errorMsg.c_str());
        }
        else
        {
            m_errorMsg = "userptr VIDIOC_REQBUFS 请求失败";
            LOG_CONDITION(false, m_errorMsg.c_str());
        }
        return false;
    }

    // 重新分配 按页大小起始地址对齐
    m_datas.assign(m_datas.size(), {size, true});
    return true;
}

Captor::Frame::Frame(size_t length, bool isAligMem)
{
    reset(length, isAligMem);
}

Captor::Frame::~Frame()
{
    freeData();
}

void Captor::Frame::deepClone(Frame &target) const
{
    target.reset(m_length, m_isAligMem);
    if (m_length != 0)
    {
        std::memcpy(target.m_data, m_data, m_length);
    }
}

void Captor::Frame::freeData()
{
    if (m_length == 0)
        return;

    free(m_data);
    m_data = nullptr;
    m_length = 0;
}

void Captor::Frame::reset(size_t length, bool isAligMem)
{
    freeData();
    m_length = length;
    m_isAligMem = isAligMem;

    if (isAligMem)
    {
        m_data = (uint8_t *)aligned_alloc(getpagesize(), m_length);
    }
    else
    {
        m_data = (uint8_t *)malloc(m_length);
    }

    if (!m_data)
    {
        m_length = 0;
    }
}

void Captor::Frame::setData(uint8_t *data, size_t length, bool isFreeOld)
{
    if (isFreeOld)
    {
        freeData();
    }

    m_length = length;
    m_data = data;
}
