#! /bin/sh
#
# mediaplayerserver
#
# description: Run mediaplayerserver daemon (cross-process media playback).
#
# The daemon serves MediaPlayer over an abstract unix socket (MPS_SOCKET_NAME);
# apps (atcVideo / atcMusic) link libmsdkclient.so and talk to it. A monitor
# loop restarts the daemon if it crashes, mirroring mediascanner_start.sh.

PIDFILE=/var/run/mediaplayer_monitor.pid

start() {
	echo "mediaplayerserver start"
	# Monitor loop (background): restart the daemon if it exits/crashes.
	while true; do
		/usr/bin/mediaplayerserver
		echo "mediaplayerserver exited, restart after 2s"
		sleep 2
	done &
	echo $! > $PIDFILE
}

stop() {
	echo "mediaplayerserver stop"
	killall -USR1 mediaplayerserver 2>/dev/null
	# kill the monitor loop
	if [ -f $PIDFILE ]; then
		kill $(cat $PIDFILE) 2>/dev/null
		rm -f $PIDFILE
	fi
}

case "$1" in
  start)
  	start
	;;
  stop)
	stop
	;;
  restart)
	stop
	start
	;;
  status)
	;;
  condrestart)
	stop
	start
	;;
  *)
	echo $"Usage: $0 {start|stop|status|restart|condrestart}"
	exit 1
esac
