#!/bin/bash

DIR=$(realpath "$(dirname "$0")")

echo "Checking veylorahd..."
veylorahd=""
for dir in \
  . \
  "$DIR" \
  "$DIR/../.." \
  "$DIR/build/release/bin" \
  "$DIR/../../build/release/bin" \
  "$DIR/build/Linux/master/release/bin" \
  "$DIR/../../build/Linux/master/release/bin" \
  "$DIR/build/Windows/master/release/bin" \
  "$DIR/../../build/Windows/master/release/bin"
do
  if test -x "$dir/veylorahd"
  then
    veylorahd="$dir/veylorahd"
    break
  fi
done
if test -z "$veylorahd"
then
  echo "veylorahd not found"
  exit 1
fi
echo "Found: $veylorahd"

TORDIR="$DIR/veylorah-over-tor"
TORRC="$TORDIR/torrc"
HOSTNAMEFILE="$TORDIR/hostname"
echo "Creating configuration..."
mkdir -p "$TORDIR"
chmod 700 "$TORDIR"
rm -f "$TORRC"
cat << EOF > "$TORRC"
ControlSocket $TORDIR/control
ControlSocketsGroupWritable 1
CookieAuthentication 1
CookieAuthFile $TORDIR/control.authcookie
CookieAuthFileGroupReadable 1
HiddenServiceDir $TORDIR
HiddenServicePort 58083 127.0.0.1:58083
EOF

echo "Starting Tor..."
nohup tor -f "$TORRC" 2> "$TORDIR/tor.stderr" 1> "$TORDIR/tor.stdout" &
ready=0
for _ in $(seq 10)
do
  sleep 1
  if test -f "$HOSTNAMEFILE"
  then
    ready=1
    break
  fi
done
if test "$ready" = 0
then
  echo "Error starting Tor"
  cat "$TORDIR/tor.stdout"
  exit 1
fi

echo "Starting veylorahd..."
HOSTNAME=$(cat "$HOSTNAMEFILE")
"$veylorahd" \
  --anonymous-inbound "$HOSTNAME":58083,127.0.0.1:58083,25 --tx-proxy tor,127.0.0.1:9050,10 \
  --detach
ready=0
for _ in $(seq 10)
do
  sleep 1
  status=$("$veylorahd" status)
  echo "$status" | grep -q "Height:"
  if test $? = 0
  then
    ready=1
    break
  fi
done
if test "$ready" = 0
then
  echo "Error starting veylorahd"
  tail -n 400 "$HOME/.veylorah/veylorah.log" | grep -Ev -e stacktrace -e "Error: Couldn't connect to daemon:" -e "src/daemon/main.cpp:.*Veylorah '" | tail -n 20
  exit 1
fi

echo "Ready. Your Tor hidden service is $HOSTNAME"
