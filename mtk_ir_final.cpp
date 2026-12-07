#include <stdint.h>

#define SYS_openat 56
#define SYS_close  57
#define SYS_write  64
#define SYS_ioctl  29
#define SYS_exit_group 94
#define AT_FDCWD   -100
#define O_RDWR     2

#define IRTX_IOC_SET_CARRIER_FREQ 0x40045200
#define IRTX_IOC_GET_SOLU_TYPE    0x80045201
#define IRTX_IOC_SET_DUTY_CYCLE   0x40045202

static inline long raw_syscall(long n, long a0, long a1, long a2, long a3) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    __asm__ __volatile__("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

struct AIBinder;
struct AIBinder_Class;
struct AParcel;

extern "C" {
    int __android_log_print(int prio, const char* tag, const char* fmt, ...);
    AIBinder_Class* AIBinder_Class_define(const char* interfaceDescriptor, void* (*onCreate)(void*), void (*onDestroy)(void*), int32_t (*onTransact)(AIBinder*, uint32_t, const AParcel*, AParcel*));
    AIBinder* AIBinder_new(const AIBinder_Class* clazz, void* args);
    int32_t AServiceManager_addService(AIBinder* binder, const char* instance);
    bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t numThreads);
    void ABinderProcess_startThreadPool();
    void ABinderProcess_joinThreadPool();
    int32_t AParcel_readInt32(const AParcel* parcel, int32_t* value);
    int32_t AParcel_writeInt32(AParcel* parcel, int32_t value);
}

static uint32_t bit_stream[16384];
static int32_t pattern[4096];

static void send_ir(int carrier_freq, const int32_t* pat, int32_t count) {
    long fd = raw_syscall(SYS_openat, AT_FDCWD, (long)"/dev/irtx", O_RDWR, 0);
    if (fd < 0) {
        __android_log_print(6, "MTK_IR_HAL", "open /dev/irtx failed: %ld", fd);
        return;
    }

    int solu = 0;
    raw_syscall(SYS_ioctl, fd, IRTX_IOC_GET_SOLU_TYPE, (long)&solu, 0);

    unsigned int freq = (unsigned int)(carrier_freq > 0 ? carrier_freq : 38000);
    raw_syscall(SYS_ioctl, fd, IRTX_IOC_SET_CARRIER_FREQ, (long)&freq, 0);

    // cycle = 3, duty_cycle = 1 -> каждый бит в памяти длится 1/3 периода несущей!
    unsigned int duty = 0x10003;
    raw_syscall(SYS_ioctl, fd, IRTX_IOC_SET_DUTY_CYCLE, (long)&duty, 0);

    for (int i = 0; i < 16384; i++) bit_stream[i] = 0;
    uint32_t bit_idx = 0;
    uint32_t total_time_us = 0;

    for (int32_t i = 0; i < count; i++) {
        int32_t us = pat[i];
        if (us <= 0) continue;
        total_time_us += (uint32_t)us;

        // Количество слотов по 1/3 периода несущей
        int64_t slots = ((int64_t)us * (int64_t)freq * 3 + 500000) / 1000000;
        if (slots < 1) slots = 1;
        int is_mark = ((i & 1) == 0);

        for (int64_t s = 0; s < slots; s++) {
            uint32_t word = bit_idx >> 5;
            if (word >= 16380) break;
            // При свечении ставим '1' в каждый 3-й слот (s % 3 == 0), формируя меандр 38 кГц со скважностью 1/3
            if (is_mark && (s % 3 == 0)) {
                bit_stream[word] |= (1U << (bit_idx & 31));
            }
            bit_idx++;
        }
    }

    uint32_t data_words = (bit_idx + 31) >> 5;
    // Драйвер ядра делает BUF0_SIZE = buf_size - 2 и читает buf_ptr[buf_size - 1] как total_time!
    bit_stream[data_words] = 0;
    bit_stream[data_words + 1] = total_time_us;
    uint32_t total_words = data_words + 2;

    long w = raw_syscall(SYS_write, fd, (long)bit_stream, total_words * sizeof(uint32_t), 0);
    __android_log_print(4, "MTK_IR_HAL", "KERNEL EXACT SENT! freq=%u count=%d total_us=%u words=%u written=%ld", freq, count, total_time_us, total_words, w);
    raw_syscall(SYS_close, fd, 0, 0, 0);
}

static void* onCreate(void* args) { return args; }
static void onDestroy(void* userData) { (void)userData; }

static int32_t onTransact(AIBinder* binder, uint32_t code, const AParcel* in, AParcel* out) {
    (void)binder;
    if (code == 1) {
        AParcel_writeInt32(out, 1);
        AParcel_writeInt32(out, 1);
        AParcel_writeInt32(out, 12);
        AParcel_writeInt32(out, 30000);
        AParcel_writeInt32(out, 60000);
        return 0;
    } else if (code == 2) {
        int32_t freq = 38000;
        int32_t count = 0;
        AParcel_readInt32(in, &freq);
        AParcel_readInt32(in, &count);
        if (count > 0 && count <= 4096) {
            for (int32_t i = 0; i < count; i++) {
                AParcel_readInt32(in, &pattern[i]);
            }
            send_ir(freq, pattern, count);
        }
        return 0;
    } else if (code == 16777215) {
        AParcel_writeInt32(out, 1);
        return 0;
    }
    return 0;
}

extern "C" void _start() {
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    AIBinder_Class* cls = AIBinder_Class_define("android.hardware.ir.IConsumerIr", onCreate, onDestroy, onTransact);
    AIBinder* binder = AIBinder_new(cls, nullptr);
    int32_t st = AServiceManager_addService(binder, "android.hardware.ir.IConsumerIr/default");
    __android_log_print(4, "MTK_IR_HAL", "addService status = %d", st);

    ABinderProcess_joinThreadPool();
    raw_syscall(SYS_exit_group, 0, 0, 0, 0);
}
