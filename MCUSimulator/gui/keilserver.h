// 讓 Keil µVision 的驅動程式 (mcusim_keil.dll) 控制模擬器。全部在 GUI 執行緒上處理。
#pragma once
#include "simulator.h"
#include <QLocalServer>
class QLocalSocket;

class KeilServer : public QObject {
    Q_OBJECT
public:
    explicit KeilServer(Simulator& sim, QObject* parent = nullptr);
    bool connected() const { return client; }
signals:
    void connectionChanged(bool on);
private:
    Simulator& sim; QLocalServer server; QLocalSocket* client = nullptr; QByteArray in;
    void accept(); void receive(); void dropped();
    QByteArray handle(uint32_t cmd, uint32_t a, uint32_t b, const QByteArray& data);
};
