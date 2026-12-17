/*
    Tests for the LX200 Autostar driver's sync: an Autostar that has not been aligned answers :CM# but
    ignores the sync and goes on reporting its old position (RA 0, DEC 0 after power-up). The driver must
    then report the sync as failed and publish the position the mount really reports, not the target.

    The driver talks to a fake Autostar #497 on a pseudo terminal. The :CM# reply is the static string the
    Meade Telescope Serial Command Protocol (revision 2010.10) gives for the Autostar. The behaviour of an
    unaligned handset was seen on a real Autostar #497 with firmware 43Eg: after a sync it still reported
    RA 0, DEC 0.

    SPDX-License-Identifier: LGPL-2.1-or-later
*/

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unistd.h>

#include "fake_serial_device.h"
#include "indilogger.h"
#include "drivers/telescope/lx200autostar.h"
#include "drivers/telescope/lx200driver.h"

// Set by checkLX200EquatorialFormat() when the driver connects.
extern int eq_format;

namespace
{

// A fake Autostar in high precision. When aligned, :CM# makes the last target its position; when not, :CM# is
// answered but changes nothing.
class FakeAutostar
{
    public:
        explicit FakeAutostar(bool aligned) : m_Aligned(aligned),
            m_Device([this](const std::string & command)
        {
            return reply(command);
        }) {}

        int driverFD() const
        {
            return m_Device.driverFD();
        }

        std::vector<std::string> commands()
        {
            return m_Device.commands();
        }

    private:
        std::string reply(const std::string &command)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (command == ":GR#")
                return m_RA + "#";
            if (command == ":GD#")
                return m_DEC + "#";
            if (command.rfind(":Sr", 0) == 0)
            {
                // :SrHH:MM:SS#
                m_TargetRA = command.substr(3, command.size() - 4);
                return "1";
            }
            if (command.rfind(":Sd", 0) == 0)
            {
                // :SdsDD*MM:SS#, reported back by :GD# as sDD*MM'SS
                m_TargetDEC = command.substr(3, command.size() - 4);
                if (m_TargetDEC.size() > 6)
                    m_TargetDEC[6] = '\'';
                return "1";
            }
            if (command == ":CM#")
            {
                if (m_Aligned)
                {
                    m_RA  = m_TargetRA;
                    m_DEC = m_TargetDEC;
                }
                return " M31 EX GAL MAG 3.5 SZ178.0'#";
            }
            return "";
        }

        bool m_Aligned;
        std::mutex m_Mutex;
        std::string m_RA {"00:00:00"};
        std::string m_DEC {"+00*00'00"};
        std::string m_TargetRA;
        std::string m_TargetDEC;
        FakeSerialDevice m_Device;
};

class AutostarUnderTest : public LX200Autostar
{
    public:
        explicit AutostarUnderTest(int fd)
        {
            // On connect the driver switches the Autostar to high precision.
            eq_format = LX200_EQ_LONG_FORMAT;
            setDeviceName("Mock Autostar");
            initProperties();
            PortFD = fd;
        }

        // Send a sync the way a client does it: switch ON_COORD_SET to SYNC, then send the coordinates.
        bool requestSync(double ra, double dec)
        {
            ISState states[3] = {ISS_OFF, ISS_OFF, ISS_ON};
            char track[] = "TRACK", slew[] = "SLEW", sync[] = "SYNC";
            char *switchNames[3] = {track, slew, sync};
            if (!ISNewSwitch(getDeviceName(), "ON_COORD_SET", states, switchNames, 3))
                return false;

            double values[2] = {ra, dec};
            char raName[] = "RA", decName[] = "DEC";
            char *names[2] = {raName, decName};
            return ISNewNumber(getDeviceName(), "EQUATORIAL_EOD_COORD", values, names, 2);
        }

        double publishedRA()
        {
            return EqNP[AXIS_RA].getValue();
        }

        double publishedDEC()
        {
            return EqNP[AXIS_DE].getValue();
        }

        IPState publishedState()
        {
            return EqNP.getState();
        }
};

// Capella, JNow, as whole seconds so the fake reports it back exactly.
const double CAPELLA_RA  = 5.0 + 18.0 / 60 + 24.0 / 3600;
const double CAPELLA_DEC = 46.0 + 1.0 / 60 + 4.0 / 3600;

}

// The handset has not been aligned: it answers :CM# but still reports RA 0, DEC 0. The sync must fail, and the
// driver must publish where the mount says it points.
TEST(LX200AutostarTest, syncIgnoredByUnalignedHandsetFails)
{
    FakeAutostar mount(false);
    ASSERT_GE(mount.driverFD(), 0);
    AutostarUnderTest driver(mount.driverFD());

    EXPECT_FALSE(driver.requestSync(CAPELLA_RA, CAPELLA_DEC));

    std::vector<std::string> commands = mount.commands();
    auto sync = std::find(commands.begin(), commands.end(), ":CM#");
    ASSERT_NE(sync, commands.end()) << "No :CM# was sent";
    EXPECT_NE(std::find(sync, commands.end(), ":GR#"), commands.end()) << "The position wasn't read after :CM#";
    EXPECT_NE(std::find(sync, commands.end(), ":GD#"), commands.end()) << "The position wasn't read after :CM#";

    EXPECT_EQ(driver.publishedState(), IPS_ALERT);
    EXPECT_NEAR(driver.publishedRA(), 0.0, 1e-6) << "The driver published the target instead of the mount's position";
    EXPECT_NEAR(driver.publishedDEC(), 0.0, 1e-6) << "The driver published the target instead of the mount's position";
}

// An aligned handset takes the sync: the sync succeeds and the published position is the one the mount reports.
TEST(LX200AutostarTest, syncTakenByAlignedHandsetSucceeds)
{
    FakeAutostar mount(true);
    ASSERT_GE(mount.driverFD(), 0);
    AutostarUnderTest driver(mount.driverFD());

    EXPECT_TRUE(driver.requestSync(CAPELLA_RA, CAPELLA_DEC));

    EXPECT_EQ(driver.publishedState(), IPS_OK);
    EXPECT_NEAR(driver.publishedRA(), CAPELLA_RA, 1.0 / 3600);
    EXPECT_NEAR(driver.publishedDEC(), CAPELLA_DEC, 1.0 / 3600);
}

int main(int argc, char **argv)
{
    // Never touch the user's real ~/.indi.
    char homeTemplate[] = "/tmp/test_lx200_autostar_home_XXXXXX";
    const char *home = mkdtemp(homeTemplate);
    if (home)
        setenv("HOME", home, 1);
    const std::string configFile = "/tmp/test_lx200_autostar_" + std::to_string(getpid()) + "_config.xml";
    setenv("INDICONFIG", configFile.c_str(), 1);
    INDI::Logger::getInstance().configure("", INDI::Logger::file_off,
                                          INDI::Logger::DBG_ERROR, INDI::Logger::DBG_ERROR);
    ::testing::InitGoogleTest(&argc, argv);
    int rc = RUN_ALL_TESTS();
    std::remove(configFile.c_str());
    std::remove((configFile + ".default").c_str());
    return rc;
}
