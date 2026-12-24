#ifndef ATC_TIME_SOURCE_H
#define ATC_TIME_SOURCE_H

#include <linux/types.h>

class TimeSource {
public:
  TimeSource() {}
  virtual ~TimeSource() {}

  virtual __s64 getRealTimeUs() = 0;
  virtual void setTimeUs(__s64 time) = 0;
  virtual void setRate(__s32 rate) = 0;
  virtual void pause() = 0;
  virtual void start() = 0;

  virtual __s64 getVideoSyncTimeUs() { return getRealTimeUs(); }
  virtual void alignBaseToVideoPts(__s64 /*videoPts*/) {}

private:
  TimeSource(const TimeSource &);
  TimeSource &operator=(const TimeSource &);
};

#endif /* ATC_TIME_SOURCE_H */
