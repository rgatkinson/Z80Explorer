#ifndef CLASSSIMZ80_H
#define CLASSSIMZ80_H

#include "ClassNetlist.h"
#include "z80state.h"
#include <QAtomicInteger>
#include <QElapsedTimer>
#include <QFuture>
#include <QTimer>

/*
 * ClassSimZ80 implements Z80 chip netlist simulator
 */
class ClassSimZ80 : public QObject, public ClassNetlist
{
    Q_OBJECT
public:
    explicit ClassSimZ80();
    bool initChip();                    // One-time chip initialization
    void readState(z80state &z);        // Reads chip state into a state structure
    uint doReset();                     // Run chip reset sequence
    uint doColdReset();                 // Return every net and transistor to its power-up state, then run the reset sequence
    void doRunsim(uint ticks);          // Run the simulation for the given number of clocks
    uint runWait(uint ticks);           // Runs the given number of half-cycles on the calling thread; returns the half-cycle count
    void stopAndWait();                 // Stops the run and waits for the sim thread to exit (GUI thread only)
    bool setPin(uint index, pin_t p);   // Sets an input pin to a value
    void driveDB(int db);               // Drives the data pins from outside to db (0-255), or lets go of them (-1)
    void setDataPinsHiZ(bool on);       // Data pins read as floating unless the chip drives them
    void setReadsDriveDB(bool on)       // Whether the trickbox's reads drive the data pins (the default) or not: the stimulus's serve events
        { m_readsDriveDB = on; }
    bool isRunning() { return m_runcount; }; // Returns true if the simulation is currently running
    uint16_t getPC()                    // Returns the current value of the PC register
        { return (readByte("reg_pch") << 8) | readByte("reg_pcl"); }
    uint getCurrentHCycle() { return m_hcycletotal; }
    uint getEstHz() { return m_estHz; }

public slots:
    void onShutdown()                   // Called when the app is closing
        { stopAndWait(); }              // Stop the running sim

private slots:
    void onTimeout();                   // Dump z80 state every 500ms when running the simulation

private:
    void handleMemRead(uint16_t ab);    // Simulated chip requested memory read
    void handleMemWrite(uint16_t ab);   // Simulated chip requested memory write
    void handleIORead(uint16_t ab);     // Simulated chip requested IO read
    void handleIOWrite(uint16_t ab);    // Simulated chip requested IO write
    void handleIrq();                   // Simulated chip requested interrupt service (to read data on the bus)

    void setDB(uint8_t db);             // Sets data bus to a value
    void set(bool on, QString name);    // Sets a named input net to pullup or pulldown status
    void release(QString name);         // Undoes set(): back to the net's own pull-up, or floating

    //----------------------- Simulator ------------------------
    void holdInReset();                 // Input pins as a reset starts them, /RESET low, and the netlist settled on them
    void halfCycle();
    bool getNetValue();
    void setTransOn(struct Trans *t);
    void setTransOff(struct Trans *t);
    void addRecalcNet(net_t n);
    void recalcNet(net_t n);
    void getNetGroup(net_t n);
    void addNetToGroup(net_t n);
#if USE_PERFORMANCE_SIM
    void recalcNetlist();
    void allNets();

    // Bitset helper functions for O(1) duplicate detection
    inline void setBit(uint64_t *bitset, net_t n) {
        assert(n <= MAX_NETS);
        bitset[n >> 6] |= (1ULL << (n & 63));
    }
    inline bool testBit(uint64_t *bitset, net_t n) {
        assert(n <= MAX_NETS);
        return bitset[n >> 6] & (1ULL << (n & 63));
    }
    inline void clearBitset(uint64_t *bitset) {
        memset(bitset, 0, 64 * sizeof(uint64_t));
    }

    net_t m_recalcList[MAX_NETS];
    int m_recalcListIndex {0};
    net_t m_list[MAX_NETS];
    int m_listIndex {0};
    net_t m_group[MAX_NETS];
    int m_groupIndex {0};

    // Bitsets for O(1) duplicate detection ((3597 + 63) / 64 = 57) where MAX_NETS is 3597
    uint64_t m_groupBitset[64];
    uint64_t m_recalcBitset[64];
#else
    QVector<net_t> allNets();
    void recalcNetlist(QVector<net_t> &list);

    QVector<net_t> recalcList;
    QVector<net_t> group;
#endif
    //----------------------------------------------------------
    QTimer m_timer;                     // Simulation heartbeat timer (500 ms)
    uint m_estHz {};                    // Estimated simulated frequency
    QElapsedTimer m_elapsed;            // Calculates elapsed time during a simulation thread run
    QAtomicInt m_runcount {};           // Simulation thread down-counts this to exit
    QAtomicInt m_hcyclecnt {};          // Simulation half-cycle count (resets on each runstart event)
    QAtomicInt m_hcycletotal {};        // Total simulation half-cycle count (resets on a chip reset)
    bool m_readsDriveDB {true};         // The trickbox's memory, IO and interrupt reads drive the data pins
    // The sim thread of the last run. m_runcount drops to zero the moment a stop is requested, while the
    // thread is still finishing its current halfCycle(); only this future says when it has really left.
    QFuture<void> m_future;
};

#endif // CLASSSIMZ80_H
