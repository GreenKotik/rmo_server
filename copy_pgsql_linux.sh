#!/usr/bin/bash

deb file:/mnt/iso/extended/ 1.8_x86-64 main contrib non-free non-free-firmware
# Astra Linux (на базе Debian)
sudo apt update
sudo apt install libpq-dev
sudo apt install postgresql-server-dev-all
sudo apt install libqt5sql5-psql
sudo apt install qt5-qmake
sudo apt install qtbase5-dev
sudo apt install qtbase5-dev-tools

# Проверяем, что драйвер установлен
ls -la /usr/lib/x86_64-linux-gnu/qt5/plugins/sqldrivers/libqsqlpsql.so
ls -la /usr/lib/qt5/plugins/sqldrivers/libqsqlpsql.so

# Если драйвер есть, но не виден — добавляем путь к библиотекам
export LD_LIBRARY_PATH=/usr/lib/x86_64-linux-gnu:$LD_LIBRARY_PATH
export QT_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins:$QT_PLUGIN_PATH

# Добавляем в .bashrc для постоянного использования
echo 'export LD_LIBRARY_PATH=/usr/lib/x86_64-linux-gnu:$LD_LIBRARY_PATH' >> ~/.bashrc
echo 'export QT_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins:$QT_PLUGIN_PATH' >> ~/.bashrc
source ~/.bashrc
