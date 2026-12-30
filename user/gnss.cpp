// SPDX-License-Identifier: APSL-2.0
// Inserted into gpsd alone: a satellite receiver in place of an iPhone's own.
// Adapted from HakiOS components/location/gnss_device.cpp (af2c2899), where the
// reasons for the layouts below are told in full. In short: gpsd loads a library
// for its receiver by name and calls 62 virtual functions of an object from it by
// their place. This is that library. The receiver is the modem's, the kernel speaks
// to it (drivers/radio/coral_gnss.h) and gives its last position to gpsd alone.
// Changed: no test files, no log on the disk, notes without positions.
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#define HK_EXPORT extern "C" __attribute__((visibility("default")))

namespace gnss {

enum Result : int { kSuccess = 1, kNotSupported = 7 };

/* POD, as gpsd sees it (gpsd copies and frees it; 0xd0 bytes, the rest zero). Offsets from gpsd. */
struct Fix {
	uint64_t gpsNs;          /* 0x00 GPS time, ns since 1980-01-06 */
	float gpsUncNs;          /* 0x08 */
	uint8_t gpsValid;        /* 0x0c */
	uint8_t _pad0[3];
	uint32_t timeField10;    /* 0x10 */
	uint32_t _pad1;
	uint64_t clockNs;        /* 0x18 receiver clock (here: mach continuous time, ns) */
	uint64_t basebandTimeNs; /* 0x20 */
	uint64_t _pad2;          /* 0x28 */
	double latitude;         /* 0x30 */
	double longitude;        /* 0x38 */
	double altWgs84;         /* 0x40 */
	double undulation;       /* 0x48 */
	double vertUnc;          /* 0x50 */
	double semiMajorHorizUnc;/* 0x58 */
	double semiMinorHorizUnc;/* 0x60 */
	double semiMajorAzimuth; /* 0x68 */
	uint32_t source;         /* 0x70 */
	uint32_t reliability;    /* 0x74 */
	uint64_t assistanceUsed; /* 0x78 */
	uint32_t gnssContent;    /* 0x80 gnss::GnssContent (0..4, libolaf's ConvertGnssContent passes the chip's
	                            value through); locationd takes a fix as "robust" -- and passes it on -- only
	                            for 3 or 4. 0 travels as "Invalid value for proto::gnss::GnssContent". */
	uint32_t _pad3;
	double speed;            /* 0x88 */
	double speedUnc;         /* 0x90 */
	double verticalSpeed;    /* 0x98 */
	double verticalSpeedUnc; /* 0xa0 */
	double course;           /* 0xa8 -1: unknown */
	double courseUnc;        /* 0xb0 */
	uint64_t fieldB8;        /* 0xb8 */
	uint32_t estTech;        /* 0xc0 gnss::EstimationTechnology (gpsd's #gdm,Position "estTech") */
	uint8_t _tail[0x0c];     /* to 0xd0 */
};
static_assert(offsetof(Fix, latitude) == 0x30, "Fix layout");
static_assert(offsetof(Fix, source) == 0x70, "Fix layout");
static_assert(offsetof(Fix, speed) == 0x88, "Fix layout");
static_assert(offsetof(Fix, gnssContent) == 0x80, "Fix layout");
static_assert(offsetof(Fix, estTech) == 0xc0, "Fix layout");

/* Everything else only travels by reference, by unique_ptr (always null from us) or in empty vectors. */
struct MeasurementReport { uint8_t _[8]; };
/*
 * One satellite, as gpsd reads it (0x90 bytes; layout from gpsd's conversion into CLP.LogEntry.PrivateData.SvInfo
 * and libolaf's gnss::SvInfo::~SvInfo, which frees the vectors at 0x18 and 0x70 and the pointer at 0x30).
 * locationd needs these: a fix with fewer than two GPS (or BeiDou) satellites heard is taken as spoofed
 * ("#imag ... multiConstFake,1") and dropped.
 */
struct SvSignal {                /* 0x20, the vector at SvInfo+0x70: one per band */
	uint8_t band;            /* 0x00 1..11 */
	uint8_t _p[3];
	uint32_t state;          /* 0x04 0..2 */
	double a, b;             /* 0x08 */
	double c;                /* 0x18 */
};
static_assert(sizeof(SvSignal) == 0x20, "SvSignal layout");
struct SvTrack { double t, x, y, z; }; /* 0x20, the vector at SvInfo+0x18 (left empty) */
struct SvInfo {
	uint32_t system;         /* 0x00 1 GPS, 2 GLONASS, 4 Galileo, 8 BeiDou, 0x10 QZSS, 0x20 NavIC */
	uint8_t prn;             /* 0x04 */
	uint8_t gloSlotSource;   /* 0x05 */
	int8_t gloFrequency;     /* 0x06 */
	uint8_t _p0;
	double d08;              /* 0x08 */
	uint8_t b10;             /* 0x10 1..4 */
	uint8_t _p1[7];
	std::vector<SvTrack> track; /* 0x18 */
	void *extra;             /* 0x30 owned; always null from us */
	double d38;              /* 0x38 */
	double d40, d48;         /* 0x40 */
	double d50;              /* 0x50 */
	float f58, f5c;          /* 0x58 */
	uint8_t tri[10];         /* 0x60 each 0..2 */
	uint8_t _p2[6];
	std::vector<SvSignal> signals; /* 0x70 */
	uint8_t b88;             /* 0x88 1..4 */
	uint8_t _p3[7];
};
static_assert(offsetof(SvInfo, track) == 0x18 && offsetof(SvInfo, extra) == 0x30, "SvInfo layout");
static_assert(offsetof(SvInfo, f58) == 0x58 && offsetof(SvInfo, tri) == 0x60, "SvInfo layout");
static_assert(offsetof(SvInfo, signals) == 0x70 && sizeof(SvInfo) == 0x90, "SvInfo layout");
struct ReceiverBandCorrections { uint8_t _[24]; };
struct TimeConversionInfo { uint8_t _[8]; };
struct KlobucharModelParameters { uint8_t _[8]; };
struct AsyncTrackingInsight;
enum SvPositionSource : int {};
struct DecodedExtendedEphemeris;
struct DecodedRti;
struct SphericalHarmonicsIonosphereParameters { uint8_t _[8]; };
enum Reliability : int {};
enum PositionAssistType : int {};
struct PositionAssistOrigin;
struct TimeTransferData;
struct SensorSample3Axis { uint8_t _[8]; };
enum MotionActivityContext : int {};
enum MovingState : int {};
enum DeviceMountState : int {};
enum SignalEnvironmentType : int {};
struct InertialOdometrySample;
struct PwrMeasurement { uint8_t _[8]; };
namespace Emergency {
struct Config;
struct SummaryReport;
namespace Cplane {
struct PositionRequest; struct PositionReport; struct MeasurementReport; struct MeasurementReportWithEstimate;
struct Context; struct AssistanceNeededReport; struct GpsReferenceTime; struct ReferenceLocation;
struct GpsNavigationModel; struct GpsAcqAssistance; struct CellFTAssistanceRequest; struct CellFTAssistance;
}
namespace Supl {
struct Init; struct Context; struct LocationId; struct SessionStatus; struct WlanMeasurementRequest;
struct WlanMeasurementList;
}
}

using Done = std::function<void(Result)>;
using Bytes = std::vector<unsigned char>;
using PvtmReport = std::function<void(std::unique_ptr<Fix>, std::unique_ptr<MeasurementReport>,
	std::vector<SvInfo> &&, std::vector<ReceiverBandCorrections> &&, std::unique_ptr<TimeConversionInfo>,
	std::unique_ptr<KlobucharModelParameters>)>;
using NmeaHandler = std::function<void(std::vector<std::string> &&)>;

/* libolaf's vtable order, slot 0..61 (two destructor slots after getObjectVersionNumber). */
class Device {
public:
	virtual unsigned getObjectVersionNumber();
	virtual ~Device();
	virtual void reset(Done) = 0;
	virtual void clear(Done) = 0;
	virtual void deleteGnssData(unsigned long long, Done) = 0;
	virtual void start(unsigned long long, Done, Done) = 0;
	virtual void stop(Done, Done) = 0;
	virtual void setPVTMReport(bool, bool, bool, bool, bool, bool, PvtmReport, Done) = 0;
	virtual void setAsyncTrackingInsightReport(std::function<void(const AsyncTrackingInsight *)>, Done) = 0;
	virtual void injectAssistanceFile(Bytes &&, SvPositionSource, std::function<void(DecodedExtendedEphemeris &&)>, Done) = 0;
	virtual void injectRtiFile(Bytes &&, std::function<void(DecodedRti &&)>, Done) = 0;
	virtual void injectSphericalHarmonicIonosphereModel(unsigned, float, std::vector<SphericalHarmonicsIonosphereParameters> &&, Done) = 0;
	virtual void injectAssistancePosition(double, double, bool, double, double, double, double, double, Reliability,
		unsigned long long, PositionAssistType, const PositionAssistOrigin &, Done) = 0;
	virtual void injectAssistanceTime(unsigned long long, unsigned long long, unsigned long long, Done) = 0;
	virtual void setNmeaHandler(unsigned long long, NmeaHandler, Done) = 0;
	virtual void startTimeTransferSession(std::function<void(Result, TimeTransferData)>, Done, Done) = 0;
	virtual void stopTimeTransferSession(Done) = 0;
	virtual void setAssistanceAccel(std::vector<SensorSample3Axis> &&, Done) = 0;
	virtual void setAssistanceGyro(std::vector<SensorSample3Axis> &&, Done) = 0;
	virtual void setAssistanceDem(unsigned long long, double, double, Done) = 0;
	virtual void setAssistanceMapVector(unsigned long long, double, double, bool, double, double, double, double,
		bool, bool, bool, bool, bool, Done) = 0;
	virtual void setAssistanceMotionActivityContext(unsigned long long, MotionActivityContext, MovingState, Reliability, Done) = 0;
	virtual void setAssistanceMountState(unsigned long long, DeviceMountState, Done) = 0;
	virtual void setAssistanceSignalEnvironment(SignalEnvironmentType, Done) = 0;
	virtual void setAssistanceSpeedConstraint(unsigned long long, double, double, double, Done) = 0;
	virtual void setAssistanceAlongTrackVelocity(unsigned long long, double, double, Done) = 0;
	virtual void setAssistanceInertialOdometry(const InertialOdometrySample &, Done) = 0;
	virtual void setThermalRiskState(unsigned long long, unsigned, Done) = 0;
	virtual void setPowerReport(std::function<void(std::unique_ptr<PwrMeasurement>)>, Done) = 0;
	virtual void setConfigSimulatorMode(bool, int, bool, Done) = 0;
	virtual void setConfigEnableGnssConstellations(unsigned, Done) = 0;
	virtual void setConfigRfBandEnable(bool, bool, Done) = 0;
	virtual void setConfigDutyCycling(bool, Done) = 0;
	virtual void setConfigNetworkFreqAssistance(bool, Done) = 0;
	virtual void setConfigCoexistence(unsigned long long, Done) = 0;
	virtual void startEmergencyPreemptiveSession(unsigned long long, Done, Done) = 0;
	virtual void stopEmergencyPreemptiveSession(Done, Done) = 0;
	virtual void setEmergencyConfig(const Emergency::Config &, Done) = 0;
	virtual void setEmergencySessionSummaryReport(std::function<Result(const Emergency::SummaryReport &)>, Done) = 0;
	virtual void setEmergencyPositionReport(std::function<Result(const Emergency::Cplane::PositionReport &)>, Done) = 0;
	virtual void setEmergencyMeasurementReport(std::function<Result(const Emergency::Cplane::MeasurementReport &)>, Done) = 0;
	virtual void setEmergencyMeasurementWithEstimateReport(std::function<Result(const Emergency::Cplane::MeasurementReportWithEstimate &)>, Done) = 0;
	virtual void startEmergencyPositionRequest(const Emergency::Cplane::PositionRequest &, const Emergency::Cplane::Context &, Done) = 0;
	virtual void startEmergencyPositionRequest(const Emergency::Cplane::PositionRequest &, Done) = 0;
	virtual void stopEmergencyPositionRequest(unsigned, Done) = 0;
	virtual void setNwAssistanceNeededReport(std::function<Result(const Emergency::Cplane::AssistanceNeededReport &)>, Done) = 0;
	virtual void setNwAssistanceGpsRefTime(const Emergency::Cplane::GpsReferenceTime &, Done) = 0;
	virtual void setNwAssistanceRefPosition(const Emergency::Cplane::ReferenceLocation &, Done) = 0;
	virtual void setNwAssistanceGpsEphemeris(const Emergency::Cplane::GpsNavigationModel &, Done) = 0;
	virtual void setNwAssistanceGpsAcquisition(const Emergency::Cplane::GpsAcqAssistance &, Done) = 0;
	virtual void setFtAssistanceNeededReport(std::function<void(const Emergency::Cplane::CellFTAssistanceRequest &)>, Done) = 0;
	virtual void injectFTAssistance(const Emergency::Cplane::CellFTAssistance &, Done) = 0;
	virtual Result decodeSuplInit(const Bytes &, Emergency::Supl::Init &) = 0;
	virtual void setSuplInit(const Bytes &, const Emergency::Supl::Context &, Done) = 0;
	virtual void setSuplInit(const Bytes &, Done) = 0;
	virtual void setSuplLocationIdNeededReport(std::function<Result()>, Done) = 0;
	virtual void setSuplLocationId(const Emergency::Supl::LocationId &, Done) = 0;
	virtual void abortSuplSession(Done) = 0;
	virtual void setSuplSessionStatusReport(std::function<void(const Emergency::Supl::SessionStatus &)>, Done) = 0;
	virtual void setSuplWlanMeasurementNeededReport(std::function<Result(const Emergency::Supl::WlanMeasurementRequest &)>, Done) = 0;
	virtual void setSuplWlanMeasurements(const Emergency::Supl::WlanMeasurementList &, Done) = 0;
};

unsigned Device::getObjectVersionNumber() { return 0xa2b; }
Device::~Device() {}

} // namespace gnss

namespace {

using namespace gnss;


// Notes for the kernel's log, a few of each kind. Never a position.
#include "motion_note.h"
#define LOG(...) do { static unsigned said; if (motion_wanted() && said++ < 4) motion_note(__VA_ARGS__); } while (0)

/* One fix's worth of position, from the kernel (or the test file). */
struct Position {
	int valid;
	double lat, lon, alt, hacc, vacc, speed, course;
	int64_t utcMs; /* 0: take the system's time */
};

bool readKernel(Position *p)
{
	/*
	 * kern.hakios.gnss: struct hakios_gnss_fix version 2 (kernel/overlay/bsd/sys/board/loc.h), the
	 * modem's last QMI LOC position report. The kernel uses no floating point, so the report's numbers
	 * come as their IEEE bits (doubles for latitude and longitude, floats for the rest) and are converted
	 * and checked here. ENODEV: the modem's location service is not there (no receiver).
	 */
	struct {
		uint32_t version, valid;
		uint64_t lat, lon;
		uint32_t alt, hacc, vacc, speed, course, has;
		int64_t utcMs;
		uint32_t satellites, sessionStatus;
	} k;
	static_assert(sizeof(k) == 64, "struct hakios_gnss_fix");
	size_t n = sizeof(k);
	if (sysctlbyname("kern.hakios.gnss", &k, &n, nullptr, 0) != 0 || n != sizeof(k) || k.version != 2)
		return false;
	auto d = [](uint64_t bits) { double v; memcpy(&v, &bits, sizeof v); return v; };
	auto f = [](uint32_t bits) { float v; memcpy(&v, &bits, sizeof v); return (double)v; };
	Position q = {0, d(k.lat), d(k.lon), 0, f(k.hacc), 0, -1, -1, 0};
	if (k.has & (1u << 0)) q.alt = f(k.alt);
	if (k.has & (1u << 1)) q.vacc = f(k.vacc);
	if (k.has & (1u << 2)) q.speed = f(k.speed);
	if (k.has & (1u << 3)) q.course = f(k.course);
	if (k.has & (1u << 4)) q.utcMs = k.utcMs;
	q.valid = k.valid && std::isfinite(q.lat) && std::isfinite(q.lon) && q.lat >= -90 && q.lat <= 90 &&
	    q.lon >= -180 && q.lon <= 180 && std::isfinite(q.hacc) && q.hacc > 0 &&
	    !(q.lat == 0 && q.lon == 0);
	if (!std::isfinite(q.speed) || q.speed < 0) q.speed = -1;
	if (!std::isfinite(q.course) || q.course < 0 || q.course >= 360) q.course = -1;
	if (!std::isfinite(q.alt)) q.alt = 0;
	if (!std::isfinite(q.vacc) || q.vacc < 0) q.vacc = 0;
	*p = q;
	return true;
}

/* Tells the kernel's QMI LOC client whether a session is wanted (it starts the modem's receiver). */
void wantKernelSession(int on)
{
	(void)sysctlbyname("kern.hakios.gnss_run", nullptr, nullptr, &on, sizeof on);
}

uint64_t machNs()
{
	static mach_timebase_info_data_t tb;
	if (!tb.denom) mach_timebase_info(&tb);
	return mach_continuous_time() * tb.numer / tb.denom;
}

/*
 * Help for the modem's receiver, as Android's location HAL gives it before a session: kern.hakios.gnss_inject
 * takes struct hakios_gnss_hint version 1 (kernel/overlay/bsd/sys/board/loc.h: keep the two together), and the
 * kernel's QMI LOC client sends it on (Inject Position, Inject UTC Time). Nothing of it is logged but the
 * uncertainties.
 */
struct GnssHint {
	uint32_t version, kind;
	uint64_t lat, lon;
	uint32_t hacc, uncMs;
	int64_t utcMs;
	uint32_t source, reserved;
};
static_assert(sizeof(GnssHint) == 48, "struct hakios_gnss_hint");

int64_t utcNowMs()
{
	struct timeval tv;
	gettimeofday(&tv, nullptr);
	return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

bool giveKernelHint(GnssHint &h)
{
	h.version = 1;
	return sysctlbyname("kern.hakios.gnss_inject", nullptr, nullptr, &h, sizeof h) == 0;
}

class HakiosDevice final : public Device {
public:
	explicit HakiosDevice(const Done &onEvent) : onEvent_(onEvent)
	{
		q_ = dispatch_queue_create("com.hakios.gnss", DISPATCH_QUEUE_SERIAL);
		LOG("gnss: gpsd has its receiver");
		/* The function gpsd hands newGnssDevice() is its "#gdm,newGnssDevice,callback": GnssDeviceManager::
		 * onNewGnssDevice(Result). libolaf answers it once the receiver has booted; until it is called gpsd's
		 * device queue waits, its watchdog stops being kicked and after 60 s gpsd force-exits (QueueHang).
		 * We have nothing to boot: answer success, a moment after gpsd has the device pointer in hand. */
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 10), q_, ^{
			if (onEvent_) onEvent_(kSuccess);
		});
	}
	~HakiosDevice() override
	{
		stopTimer();
	}

	/* Answer a completion on our queue, never inside gpsd's own call (it may hold its locks there). */
	void answer(const Done &d, Result r, const char *what)
	{
		if (!d) return;
		Done *copy = new Done(d);
		(void)what;
		dispatch_async(q_, ^{ (*copy)(r); delete copy; });
	}

	void reset(Done d) override { answer(d, kSuccess, "reset"); }
	void clear(Done d) override { answer(d, kSuccess, "clear"); }
	void deleteGnssData(unsigned long long, Done d) override { answer(d, kSuccess, "deleteGnssData"); }
	void start(unsigned long long, Done accepted, Done completed) override
	{
		answer(accepted, kSuccess, "start.accepted");
		dispatch_async(q_, ^{ startTimer(); });
		answer(completed, kSuccess, "start.completed");
	}
	void stop(Done accepted, Done completed) override
	{
		answer(accepted, kSuccess, "stop.accepted");
		dispatch_async(q_, ^{ stopTimer(); });
		answer(completed, kSuccess, "stop.completed");
	}
	void setPVTMReport(bool, bool, bool, bool, bool, bool, PvtmReport cb, Done done) override
	{
		PvtmReport *copy = new PvtmReport(cb);
		dispatch_async(q_, ^{ delete pvtm_; pvtm_ = copy; });
		answer(done, kSuccess, "setPVTMReport");
	}
	void setAsyncTrackingInsightReport(std::function<void(const AsyncTrackingInsight *)>, Done d) override { answer(d, kNotSupported, "asyncTracking"); }
	void injectAssistanceFile(Bytes &&, SvPositionSource, std::function<void(DecodedExtendedEphemeris &&)>, Done d) override { answer(d, kSuccess, "injectAssistanceFile"); }
	void injectRtiFile(Bytes &&, std::function<void(DecodedRti &&)>, Done d) override { answer(d, kSuccess, "injectRtiFile"); }
	void injectSphericalHarmonicIonosphereModel(unsigned, float, std::vector<SphericalHarmonicsIonosphereParameters> &&, Done d) override { answer(d, kNotSupported, "ionoModel"); }
	/*
	 * locationd's position from elsewhere (Wi-Fi, mostly). gpsd's own log names the fields: latitude, longitude,
	 * altValid, then the altitude and its uncertainties (vertUncM, semiMajUncM, semiMinUncM), reliability, a
	 * mach time, the type. The receiver gets the position with the semi-major axis as its circular uncertainty.
	 */
	void injectAssistancePosition(double lat, double lon, bool altValid, double alt, double u1, double u2, double u3, double u4,
		Reliability rel, unsigned long long mach, PositionAssistType type, const PositionAssistOrigin &, Done d) override
	{
		(void)alt;
		(void)altValid; (void)u1; (void)u4; (void)rel; (void)mach; (void)type;
		double hacc = u2;
		if (!std::isfinite(hacc) || hacc <= 0 || hacc > 1e6) hacc = std::isfinite(u3) && u3 > 0 && u3 < 1e6 ? u3 : 1000;
		bool ok = std::isfinite(lat) && std::isfinite(lon) && lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 &&
		    !(lat == 0 && lon == 0);
		if (ok) {
			GnssHint h{};
			float f = (float)hacc;
			h.kind = 1;
			memcpy(&h.lat, &lat, 8);
			memcpy(&h.lon, &lon, 8);
			memcpy(&h.hacc, &f, 4);
			h.utcMs = utcNowMs();
			h.source = 3;   /* Wi-Fi: what locationd's assistance position is */
			ok = giveKernelHint(h);
		}
		answer(d, ok ? kSuccess : kNotSupported, "injectAssistancePosition");
	}
	/*
	 * The time: gpsd logs it as gpsNs, machNs, uncNs. GPS time (ns since 1980-01-06) is the one past 1e18; of the
	 * other two the mach time is the one near now; what is left is the uncertainty. It goes on as UTC, carried
	 * forward to now.
	 */
	void injectAssistanceTime(unsigned long long a, unsigned long long b, unsigned long long c, Done d) override
	{
		uint64_t now = machNs();
		/* (seen: a = GPS ns, b = 100000000 -- the uncertainty, 0.1 s --, c = mach ns: which is mach is told by
		 * nearness to now, not by being small, as early in a boot the uncertainty is near now too) */
		unsigned long long v[3] = {a, b, c}, gps = 0, mach = 0, unc = ~0ull;
		int gi = -1, mi = -1;
		for (int i = 0; i < 3; i++) if (v[i] > 1000000000000000000ull) { gps = v[i]; gi = i; }
		uint64_t best = ~0ull;
		for (int i = 0; i < 3; i++) {
			if (i == gi) continue;
			uint64_t dist = v[i] > now ? v[i] - now : now - v[i];
			if (dist < best) { best = dist; mi = i; }
		}
		if (mi >= 0 && best < 3600ull * 1000000000ull) mach = v[mi];
		for (int i = 0; i < 3; i++) if (i != gi && i != mi) unc = v[i];
		bool ok = gps && mach && unc != ~0ull;
		if (ok) {
			GnssHint h{};
			int64_t ageNs = (int64_t)(now - mach);
			/* UTC = GPS - 18 leap seconds, GPS time counted from Unix 315964800 */
			h.kind = 2;
			h.utcMs = (int64_t)(gps / 1000000ull) + 315964800000LL - 18000LL + ageNs / 1000000;
			h.uncMs = (uint32_t)std::min<unsigned long long>(unc / 1000000ull + 1, 60000ull);
			ok = giveKernelHint(h);
		}
		answer(d, ok ? kSuccess : kNotSupported, "injectAssistanceTime");
	}
	void setNmeaHandler(unsigned long long, NmeaHandler, Done d) override { answer(d, kSuccess, "setNmeaHandler"); }
	void startTimeTransferSession(std::function<void(Result, TimeTransferData)>, Done a, Done c) override
	{
		answer(a, kNotSupported, "timeTransfer.accepted");
		(void)c;
	}
	void stopTimeTransferSession(Done d) override { answer(d, kSuccess, "stopTimeTransfer"); }
	void setAssistanceAccel(std::vector<SensorSample3Axis> &&, Done d) override { answer(d, kSuccess, "accel"); }
	void setAssistanceGyro(std::vector<SensorSample3Axis> &&, Done d) override { answer(d, kSuccess, "gyro"); }
	void setAssistanceDem(unsigned long long, double, double, Done d) override { answer(d, kSuccess, "dem"); }
	void setAssistanceMapVector(unsigned long long, double, double, bool, double, double, double, double,
		bool, bool, bool, bool, bool, Done d) override { answer(d, kSuccess, "mapVector"); }
	void setAssistanceMotionActivityContext(unsigned long long, MotionActivityContext, MovingState, Reliability, Done d) override { answer(d, kSuccess, "motion"); }
	void setAssistanceMountState(unsigned long long, DeviceMountState, Done d) override { answer(d, kSuccess, "mount"); }
	void setAssistanceSignalEnvironment(SignalEnvironmentType, Done d) override { answer(d, kSuccess, "signalEnv"); }
	void setAssistanceSpeedConstraint(unsigned long long, double, double, double, Done d) override { answer(d, kSuccess, "speedConstraint"); }
	void setAssistanceAlongTrackVelocity(unsigned long long, double, double, Done d) override { answer(d, kSuccess, "alongTrack"); }
	void setAssistanceInertialOdometry(const InertialOdometrySample &, Done d) override { answer(d, kNotSupported, "inertialOdometry"); }
	void setThermalRiskState(unsigned long long, unsigned, Done d) override { answer(d, kSuccess, "thermal"); }
	void setPowerReport(std::function<void(std::unique_ptr<PwrMeasurement>)>, Done d) override { answer(d, kSuccess, "powerReport"); }
	void setConfigSimulatorMode(bool, int, bool, Done d) override { answer(d, kSuccess, "simulatorMode"); }
	void setConfigEnableGnssConstellations(unsigned, Done d) override { answer(d, kSuccess, "constellations"); }
	void setConfigRfBandEnable(bool, bool, Done d) override { answer(d, kSuccess, "rfBand"); }
	void setConfigDutyCycling(bool, Done d) override { answer(d, kSuccess, "dutyCycling"); }
	void setConfigNetworkFreqAssistance(bool, Done d) override { answer(d, kSuccess, "netFreq"); }
	void setConfigCoexistence(unsigned long long, Done d) override { answer(d, kSuccess, "coex"); }
	void startEmergencyPreemptiveSession(unsigned long long, Done a, Done c) override { answer(a, kNotSupported, "e911preempt"); (void)c; }
	void stopEmergencyPreemptiveSession(Done a, Done c) override { answer(a, kNotSupported, "e911preemptStop"); (void)c; }
	void setEmergencyConfig(const Emergency::Config &, Done d) override { answer(d, kNotSupported, "e911config"); }
	void setEmergencySessionSummaryReport(std::function<Result(const Emergency::SummaryReport &)>, Done d) override { answer(d, kSuccess, "e911summary"); }
	void setEmergencyPositionReport(std::function<Result(const Emergency::Cplane::PositionReport &)>, Done d) override { answer(d, kSuccess, "e911pos"); }
	void setEmergencyMeasurementReport(std::function<Result(const Emergency::Cplane::MeasurementReport &)>, Done d) override { answer(d, kSuccess, "e911meas"); }
	void setEmergencyMeasurementWithEstimateReport(std::function<Result(const Emergency::Cplane::MeasurementReportWithEstimate &)>, Done d) override { answer(d, kSuccess, "e911measEst"); }
	void startEmergencyPositionRequest(const Emergency::Cplane::PositionRequest &, const Emergency::Cplane::Context &, Done d) override { answer(d, kNotSupported, "e911req"); }
	void startEmergencyPositionRequest(const Emergency::Cplane::PositionRequest &, Done d) override { answer(d, kNotSupported, "e911req2"); }
	void stopEmergencyPositionRequest(unsigned, Done d) override { answer(d, kSuccess, "e911stop"); }
	void setNwAssistanceNeededReport(std::function<Result(const Emergency::Cplane::AssistanceNeededReport &)>, Done d) override { answer(d, kSuccess, "nwAssistNeeded"); }
	void setNwAssistanceGpsRefTime(const Emergency::Cplane::GpsReferenceTime &, Done d) override { answer(d, kNotSupported, "nwRefTime"); }
	void setNwAssistanceRefPosition(const Emergency::Cplane::ReferenceLocation &, Done d) override { answer(d, kNotSupported, "nwRefPos"); }
	void setNwAssistanceGpsEphemeris(const Emergency::Cplane::GpsNavigationModel &, Done d) override { answer(d, kNotSupported, "nwEph"); }
	void setNwAssistanceGpsAcquisition(const Emergency::Cplane::GpsAcqAssistance &, Done d) override { answer(d, kNotSupported, "nwAcq"); }
	void setFtAssistanceNeededReport(std::function<void(const Emergency::Cplane::CellFTAssistanceRequest &)>, Done d) override { answer(d, kSuccess, "ftNeeded"); }
	void injectFTAssistance(const Emergency::Cplane::CellFTAssistance &, Done d) override { answer(d, kNotSupported, "ft"); }
	Result decodeSuplInit(const Bytes &, Emergency::Supl::Init &) override { return kNotSupported; }
	void setSuplInit(const Bytes &, const Emergency::Supl::Context &, Done d) override { answer(d, kNotSupported, "suplInit"); }
	void setSuplInit(const Bytes &, Done d) override { answer(d, kNotSupported, "suplInit2"); }
	void setSuplLocationIdNeededReport(std::function<Result()>, Done d) override { answer(d, kSuccess, "suplLocIdNeeded"); }
	void setSuplLocationId(const Emergency::Supl::LocationId &, Done d) override { answer(d, kNotSupported, "suplLocId"); }
	void abortSuplSession(Done d) override { answer(d, kSuccess, "suplAbort"); }
	void setSuplSessionStatusReport(std::function<void(const Emergency::Supl::SessionStatus &)>, Done d) override { answer(d, kSuccess, "suplStatus"); }
	void setSuplWlanMeasurementNeededReport(std::function<Result(const Emergency::Supl::WlanMeasurementRequest &)>, Done d) override { answer(d, kSuccess, "suplWlanNeeded"); }
	void setSuplWlanMeasurements(const Emergency::Supl::WlanMeasurementList &, Done d) override { answer(d, kNotSupported, "suplWlan"); }

private:
	void startTimer()
	{
		if (timer_) return;
		timer_ = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, q_);
		dispatch_source_set_timer(timer_, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), NSEC_PER_SEC, NSEC_PER_SEC / 20);
		dispatch_source_set_event_handler(timer_, ^{ tick(); });
		dispatch_resume(timer_);
		wantKernelSession(1);
		LOG("gnss: gpsd begins a session");
	}
	void stopTimer()
	{
		if (!timer_) return;
		dispatch_source_cancel(timer_);
		dispatch_release(timer_);
		timer_ = nullptr;
		wantKernelSession(0);
		LOG("gnss: gpsd ends its session");
	}
	void tick()
	{
		Position p;
		if (!readKernel(&p)) { noFix("no receiver"); return; }
		if (!p.valid) { noFix("no position yet"); return; }
		if (!pvtm_ || !*pvtm_) { noFix("no PVTM callback"); return; }

		std::unique_ptr<Fix> fix(new Fix());
		memset(fix.get(), 0, sizeof(Fix));
		int64_t utcMs = p.utcMs;
		if (!utcMs) { struct timeval tv; gettimeofday(&tv, nullptr); utcMs = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000; }
		/* GPS time: UTC + 18 leap seconds, counted from 1980-01-06 (Unix 315964800) */
		fix->gpsNs = (uint64_t)(utcMs - 315964800000LL + 18000LL) * 1000000ULL;
		fix->gpsUncNs = 100.0f;
		fix->gpsValid = 1;
		fix->clockNs = machNs();
		fix->latitude = p.lat;
		fix->longitude = p.lon;
		fix->altWgs84 = p.alt;
		fix->undulation = 0.0;
		fix->vertUnc = p.vacc > 0 ? p.vacc : 10.0;
		fix->semiMajorHorizUnc = p.hacc > 0 ? p.hacc : 10.0;
		fix->semiMinorHorizUnc = fix->semiMajorHorizUnc;
		fix->semiMajorAzimuth = 0.0;
		fix->reliability = 75;   /* locationd accepts 25, 50, 75 */
		fix->gnssContent = 3;    /* the lowest value locationd counts as robust (see the field) */
		fix->estTech = 0;
		fix->speed = p.speed >= 0 ? p.speed : 0.0;
		fix->speedUnc = 0.5;
		fix->verticalSpeed = 0.0;
		fix->verticalSpeedUnc = 0.5;
		fix->course = p.course >= 0 && p.course < 360 ? p.course : -1.0;
		fix->courseUnc = 10.0;

		if (++sent_ == 1 || sent_ % 120 == 0)
			LOG("gnss: position %llu given to gpsd, to %.0f m", sent_, fix->semiMajorHorizUnc);
		std::vector<SvInfo> sv;
		std::vector<ReceiverBandCorrections> rbc;
		(*pvtm_)(std::move(fix), nullptr, std::move(sv), std::move(rbc), nullptr, nullptr);
	}
	void noFix(const char *why)
	{
		if (++missed_ == 1 || missed_ % 60 == 0)
			LOG("gnss: %s, %llu times", why, missed_);
	}

	dispatch_queue_t q_;
	dispatch_source_t timer_ = nullptr;
	PvtmReport *pvtm_ = nullptr;
	Done onEvent_;
	unsigned long long sent_ = 0, missed_ = 0;
};

} // namespace

/*
 * gpsd's own transport to the receiver. Before it calls newGnssDevice() gpsd builds the receiver's HAL and
 * opens it: GnssHal::CommPcie::openInternal() -> TelephonyBasebandPCITransportInitParameters(&p), channel 14
 * (GNSS on the iPhone 11's baseband PCIe link), then TelephonyBasebandPCITransportCreate(&this->transport, &p).
 * There is no AppleBasebandPCI here, so that fails every 5 s for ~70 s and the queue watchdog ends gpsd --
 * our device is never created. With this library inserted into gpsd (kern.exec_inject: "LIB gpsd"), the
 * calls gpsd imports from /usr/lib/libPCITransport.dylib are interposed: the transport "opens", every write
 * is taken (CommPcie::write calls the transport's first word: write(t, data, len, &written, 1, 1000, NULL)),
 * nothing is ever read, and the time-sync calls answer "no" so gpsd does not wait on their promise. Our
 * device does not use the HAL at all.
 */
extern "C" {
bool TelephonyBasebandPCITransportCreate(void *, void *, void *, void *);
bool TelephonyBasebandPCITransportRegisterTimeEvent(void *, void *, void *, void *);
bool TelephonyBasebandPCITransportDeregisterTimeEvent(void *, void *, void *, void *);
bool TelephonyBasebandPCITransportTimesync(void *, void *, void *, void *);
void TelephonyUtilTransportFree(void *);
}

namespace {
bool hk_pcie_write(void *, const uint8_t *data, size_t len, uint32_t *written, int, int, void *)
{
	if (written) *written = (uint32_t)len;
	(void)data;
	return true;
}

bool hk_pcie_create(void *transport, void *, void *, void *)
{
	*(void **)transport = (void *)hk_pcie_write; /* the transport's first word: its write function */
	return true;
}
bool hk_pcie_no(void *, void *, void *, void *) { return false; }

/*
 * The library gpsd opens is its platform's, /usr/lib/libolaf.dylib, unless the preference
 * ForceGnssDeviceLibraryName says otherwise. Rather than depend on a preference (cfprefsd keeps what it read
 * for _gpsd), gpsd's dlopen of libolaf is answered with this library, which is already loaded in it.
 */
void *hk_dlopen(const char *path, int mode)
{
	if (path && strcmp(path, "/usr/lib/libolaf.dylib") == 0) {
		Dl_info self;
		if (dladdr((const void *)hk_pcie_create, &self) && self.dli_fname) {
			LOG("gnss: gpsd takes this library as its receiver's");
			return dlopen(self.dli_fname, mode);
		}
	}
	return dlopen(path, mode);
}
void hk_pcie_free(void *transport)
{
	if (transport && *(void **)transport == (void *)hk_pcie_write) *(void **)transport = nullptr;
}

__attribute__((used)) const struct { const void *replacement, *replacee; } interposed[]
	__attribute__((section("__DATA,__interpose"))) = {
	{ (const void *)hk_pcie_create, (const void *)TelephonyBasebandPCITransportCreate },
	{ (const void *)hk_pcie_no, (const void *)TelephonyBasebandPCITransportRegisterTimeEvent },
	{ (const void *)hk_pcie_no, (const void *)TelephonyBasebandPCITransportDeregisterTimeEvent },
	{ (const void *)hk_pcie_no, (const void *)TelephonyBasebandPCITransportTimesync },
	{ (const void *)hk_pcie_free, (const void *)TelephonyUtilTransportFree },
	{ (const void *)hk_dlopen, (const void *)dlopen },
};
} // namespace

HK_EXPORT int getGnssDeviceVersion(void) { return 0xa2b; }

HK_EXPORT const char *getVersionString(void) { return "host,coral-gnss 1,FW,modem QMI LOC"; }

HK_EXPORT gnss::Device *newGnssDevice(void *hal, void *supl, const gnss::Done *onEvent)
{
	(void)hal; (void)supl; /* gpsd's HAL objects stay with gpsd, which destroys them after this call */
	return new HakiosDevice(onEvent ? *onEvent : gnss::Done());
}

/* gpsd asks for the test device only with its own test preferences; answer with ours as well. */
HK_EXPORT gnss::Device *newGnssDeviceTest(void *hal, void *supl, const gnss::Done *onEvent)
{
	return newGnssDevice(hal, supl, onEvent);
}

// The name that tools/inject.py looks for. The work begins when gpsd asks for its receiver.
extern "C" __attribute__((constructor, visibility("hidden"))) void coral_gnss_start(void)
{
	LOG("gnss: beside gpsd");
}
