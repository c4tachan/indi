/*
    LX200 Autostar
    Copyright (C) 2003 Jasem Mutlaq (mutlaqja@ikarustech.com)

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public
    License along with this library; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA

*/

#pragma once

#include "lx200generic.h"

class LX200Autostar : public LX200Generic
{
    public:
        LX200Autostar();

        const char *getDefaultName() override;
        //virtual void ISGetProperties(const char *dev) override;
        //virtual bool ISNewNumber(const char *dev, const char *name, double values[], char *names[], int n) override;
        //virtual bool ISNewSwitch(const char *dev, const char *name, ISState *states, char *names[], int n) override;
        virtual void getBasicData() override;

    protected:
        virtual bool initProperties() override;
        virtual bool updateProperties() override;

        virtual bool SetFocuserSpeed(int speed) override;

        // Reads the position back after :CM#: an unaligned Autostar answers :CM# but does not sync.
        virtual bool Sync(double ra, double dec) override;

        // Largest distance in degrees between the sync target and the position read back after a sync. The low
        // precision format reads RA in tenths of a minute (1.5 arcmin at the equator) and DEC in arcminutes.
        static constexpr double SYNC_TOLERANCE = 0.1;

        // Read the position back after a sync. Derived drivers whose mounts were not tested with it switch it off.
        bool verifySync {true};

        ITextVectorProperty VersionTP;
        IText VersionT[5] {};

        //        INumberVectorProperty FocusSpeedNP;
        //        INumber FocusSpeedN[1];
};
