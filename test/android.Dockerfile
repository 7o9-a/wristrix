# An Android emulator that also runs without hardware virtualisation, slowly
FROM wristrix-android
RUN apt-get update && apt-get install -y --no-install-recommends libpulse0 libnss3 libx11-6 libxcb1 libxkbfile1 libgl1 libdbus-1-3 libasound2t64 && rm -rf /var/lib/apt/lists/*
RUN yes | $ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager emulator "system-images;android-30;default;x86_64" >/dev/null \
	&& echo no | $ANDROID_HOME/cmdline-tools/latest/bin/avdmanager create avd -n test -k "system-images;android-30;default;x86_64" -d pixel
ENV PATH=/opt/android/platform-tools:/opt/android/emulator:/opt/java/openjdk/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
