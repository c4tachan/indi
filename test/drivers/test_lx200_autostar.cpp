/*
    Regression tests for the LX200 Autostar driver (indi_lx200autostar):
    - An Autostar that is not aligned answers :CM# but keeps its position. The driver must read the position back
      and report the sync as failed instead of "Synchronization successful." with the target published as the
      position (#2578).
    - A sync that the mount accepts still succeeds and publishes the position the mount reports.

    The driver talks to a fake Autostar on a pseudo terminal, connected the way a client does it. Where its replies
    come from is noted at each of them.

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
#include <vector>

#include "fake_serial_device.h"
#include "indicom.h"
#include "indilogger.h"
#include "drivers/telescope/lx200autostar.h"

namespace
{

const char *DEVICE_NAME = "Mock Autostar";

// LX200 commands from ':' to '#', and the single ACK byte (0x06) the driver sends to check the connection, recorded
// as "<ACK>".
size_t autostarFramer(const std::string &received, size_t &start)
{
    for (start = 0; start < received.size(); start++)
    {
        if (received[start] == 0x06)
            return 1;
        if (received[start] == ':')
        {
            size_t end = received.find('#', start);
            return end == std::string::npos ? 0 : end - start + 1;
        }
    }
    return 0;
}

std::string sexa(double value, bool sign)
{
    // High precision: HH:MM:SS# and sDD*MM:SS# (Meade Telescope Serial Command Protocol, Revision 2010.10, :GR#
    // and :GD#; the Autostar sends ASCII 223 where the document shows '*').
    char text[32];
    int total = static_cast<int>(std::lround(std::fabs(value) * 3600));
    if (sign)
        snprintf(text, sizeof(text), "%c%02d\xdf%02d:%02d#", value < 0 ? '-' : '+', total / 3600, (total / 60) % 60,
                 total % 60);
    else
        snprintf(text, sizeof(text), "%02d:%02d:%02d#", total / 3600, (total / 60) % 60, total % 60);
    return text;
}

// Fake Autostar 497. It keeps a position and a target; :CM# moves the position to the target only when aligned.
class FakeAutostar
{
    public:
        FakeAutostar() : m_Device([this](const std::string & command)
        {
            return reply(command);
        }, autostarFramer) {}

        std::string portName()
        {
            const char *name = m_Device.driverFD() >= 0 ? ttyname(m_Device.driverFD()) : nullptr;
            return name ? name : "";
        }

        void setAligned(bool aligned)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Aligned = aligned;
        }

        void setPosition(double ra, double dec)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_RA = ra;
            m_DEC = dec;
        }

        std::vector<std::string> commands()
        {
            return m_Device.commands();
        }

        void clear()
        {
            m_Device.clear();
        }

    private:
        std::string reply(const std::string &command)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            // Meade protocol 2010.10: ACK answers 'A' for an alt-az mount, without '#'.
            if (command == "\x06")
                return "A";
            if (command == ":GR#")
                return sexa(m_RA, false);
            if (command == ":GD#")
                return sexa(m_DEC, true);
            // Meade protocol 2010.10: :Sr and :Sd answer '1' when the value is valid.
            if (command.rfind(":Sr", 0) == 0 || command.rfind(":Sd", 0) == 0)
            {
                double value = 0;
                if (f_scansexa(command.substr(3, command.size() - 4).c_str(), &value) != 0)
                    return "0";
                (command[2] == 'r' ? m_TargetRA : m_TargetDEC) = value;
                return "1";
            }
            // Meade protocol 2010.10: an Autostar answers :CM# with this static string. It is assumed here that an
            // Autostar that is not aligned gives the same answer: the driver before the fix logged a successful sync
            // on such a mount (#2578), and a missing answer would have made it fail after its read timeout.
            if (command == ":CM#")
            {
                if (m_Aligned)
                {
                    m_RA = m_TargetRA;
                    m_DEC = m_TargetDEC;
                }
                return " M31 EX GAL MAG 3.5 SZ178.0'#";
            }
            // Queries sent at connect, answered in the formats of the Meade protocol 2010.10 so that the connection
            // does not wait for read timeouts. The version number is the firmware of the Autostar 497 in #2578;
            // the other values are made up.
            if (command == ":Gc#")
                return "24#";
            if (command == ":GVP#")
                return "Autostar#";
            if (command == ":GVN#")
                return "43Eg#";
            if (command == ":GVD#")
                return "Jan 01 2005#";
            if (command == ":GVT#")
                return "12:00:00#";
            if (command == ":GVF#")
                return "Autostar 43Eg#";
            if (command == ":GM#")
                return "Site 1#";
            if (command == ":GT#")
                return "60.1#";
            if (command == ":GG#")
                return "+00#";
            if (command == ":Gt#")
                return "+50\xdf" "00#";
            if (command == ":Gg#")
                return "-008\xdf" "00#";
            if (command == ":GL#")
                return "21:00:00#";
            if (command == ":GC#")
                return "12/18/26#";
            // Other commands get no answer; the driver logs an error for the queries among them and goes on.
            return "";
        }

        std::mutex m_Mutex;
        bool m_Aligned {true};
        // Not aligned, the 43Eg firmware reports RA 0, DEC 0 (#2578); the aligned tests set their own position.
        double m_RA {0}, m_DEC {0};
        double m_TargetRA {0}, m_TargetDEC {0};
        FakeSerialDevice m_Device;
};

class AutostarUnderTest : public LX200Autostar
{
    public:
        AutostarUnderTest()
        {
            setDeviceName(DEVICE_NAME);
        }

        // As at a client's first getProperties (this also runs initProperties()), then connect the way a client does
        // it: port, then CONNECT. Auto search is switched off so a failed connection doesn't scan the real serial
        // ports of the machine running the test. Location and time are not sent at connect.
        bool connectTo(const std::string &port)
        {
            ISGetProperties(nullptr);

            ISState autoSearch[2] = {ISS_OFF, ISS_ON};
            char enabled[] = "INDI_ENABLED", disabled[] = "INDI_DISABLED";
            char *autoSearchNames[2] = {enabled, disabled};
            ISNewSwitch(getDeviceName(), "DEVICE_AUTO_SEARCH", autoSearch, autoSearchNames, 2);

            std::string portText = port;
            char portName[] = "PORT";
            char *texts[1] = {&portText[0]};
            char *textNames[1] = {portName};
            ISNewText(getDeviceName(), "DEVICE_PORT", texts, textNames, 1);

            return pressSwitch("CONNECTION", "CONNECT", "DISCONNECT") && isConnected();
        }

        // ON_COORD_SET -> SYNC, then EQUATORIAL_EOD_COORD, as a client syncs.
        bool requestSync(double ra, double dec)
        {
            std::string sync = "SYNC";
            ISState states[1] = {ISS_ON};
            char *names[1] = {&sync[0]};
            ISNewSwitch(getDeviceName(), "ON_COORD_SET", states, names, 1);

            std::string raName = "RA", decName = "DEC";
            double values[2] = {ra, dec};
            char *numberNames[2] = {&raName[0], &decName[0]};
            return ISNewNumber(getDeviceName(), "EQUATORIAL_EOD_COORD", values, numberNames, 2);
        }

        double publishedRA()
        {
            return EqNP[AXIS_RA].getValue();
        }

        double publishedDEC()
        {
            return EqNP[AXIS_DE].getValue();
        }

        IPState eqState()
        {
            return EqNP.getState();
        }

    private:
        bool pressSwitch(const char *property, const char *on, const char *off)
        {
            std::string onName = on, offName = off;
            ISState states[2] = {ISS_ON, ISS_OFF};
            char *names[2] = {&onName[0], &offName[0]};
            return ISNewSwitch(getDeviceName(), property, states, names, 2);
        }
};

// Silences what the driver publishes on stdout while it is alive.
class Quiet
{
    public:
        Quiet()
        {
            fflush(stdout);
            m_Saved = dup(STDOUT_FILENO);
            m_Null = fopen("/dev/null", "w");
            if (m_Null)
                dup2(fileno(m_Null), STDOUT_FILENO);
        }
        ~Quiet()
        {
            fflush(stdout);
            if (m_Saved >= 0)
            {
                dup2(m_Saved, STDOUT_FILENO);
                close(m_Saved);
            }
            if (m_Null)
                fclose(m_Null);
        }
    private:
        int m_Saved {-1};
        FILE *m_Null {nullptr};
};

const double TARGET_RA  = 5.0 + 35.0 / 60 + 17.0 / 3600;  // 05:35:17
const double TARGET_DEC = -(5.0 + 23.0 / 60 + 28.0 / 3600); // -05:23:28

bool contains(const std::vector<std::string> &commands, const std::string &command)
{
    return std::find(commands.begin(), commands.end(), command) != commands.end();
}

}

// #2578: an unaligned Autostar answers :CM# but stays at RA 0, DEC 0. The sync must fail, and the driver must publish
// the position the mount reports, not the target.
TEST(LX200AutostarTest, syncIgnoredByUnalignedMountFails)
{
    FakeAutostar mount;
    ASSERT_FALSE(mount.portName().empty());
    mount.setAligned(false);
    AutostarUnderTest driver;
    bool synced = true;
    {
        Quiet quiet;
        ASSERT_TRUE(driver.connectTo(mount.portName()));
        mount.clear();
        synced = driver.requestSync(TARGET_RA, TARGET_DEC);
    }
    std::vector<std::string> commands = mount.commands();

    ASSERT_TRUE(contains(commands, ":CM#")) << "No sync reached the mount";
    EXPECT_FALSE(synced) << "A sync the mount ignored was reported as successful";
    EXPECT_EQ(driver.eqState(), IPS_ALERT);
    EXPECT_NEAR(driver.publishedRA(), 0, 1e-3) << "The target was published as the position";
    EXPECT_NEAR(driver.publishedDEC(), 0, 1e-3) << "The target was published as the position";
}

// A sync the mount accepts succeeds; the published position is the one read back from the mount.
TEST(LX200AutostarTest, syncAcceptedByAlignedMountSucceeds)
{
    FakeAutostar mount;
    ASSERT_FALSE(mount.portName().empty());
    mount.setPosition(5.5, -5.0);
    AutostarUnderTest driver;
    bool synced = false;
    {
        Quiet quiet;
        ASSERT_TRUE(driver.connectTo(mount.portName()));
        mount.clear();
        synced = driver.requestSync(TARGET_RA, TARGET_DEC);
    }
    std::vector<std::string> commands = mount.commands();

    ASSERT_TRUE(contains(commands, ":CM#")) << "No sync reached the mount";
    EXPECT_TRUE(synced);
    EXPECT_EQ(driver.eqState(), IPS_OK);
    EXPECT_NEAR(driver.publishedRA(), TARGET_RA, 1.0 / 3600);
    EXPECT_NEAR(driver.publishedDEC(), TARGET_DEC, 1.0 / 3600);
    // A sync only sets the target and syncs: nothing that moves the mount.
    for (const auto &command : commands)
        EXPECT_TRUE(command.rfind(":M", 0) != 0) << "A sync sent a motion command: " << command;
}

int main(int argc, char **argv)
{
    // Never touch the user's real ~/.indi (park data is written to $HOME/.indi).
    char homeTemplate[] = "/tmp/test_lx200_autostar_home_XXXXXX";
    const char *home = mkdtemp(homeTemplate);
    if (home)
        setenv("HOME", home, 1);
    // Never read or write the user's real driver configuration.
    const std::string configFile = "/tmp/test_lx200_autostar_" + std::to_string(getpid()) + "_config.xml";
    setenv("INDICONFIG", configFile.c_str(), 1);
    INDI::Logger::getInstance().configure("", INDI::Logger::file_off,
                                          INDI::Logger::DBG_ERROR, INDI::Logger::DBG_ERROR);
    ::testing::InitGoogleTest(&argc, argv);
    int rc = RUN_ALL_TESTS();
    std::remove(configFile.c_str());
    std::remove((configFile + ".default").c_str());
    if (home)
    {
        const std::string parkData = std::string(home) + "/.indi/ParkData.xml";
        std::remove(parkData.c_str());
        std::remove((std::string(home) + "/.indi").c_str());
        std::remove(home);
    }
    return rc;
}
