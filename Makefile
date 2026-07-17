#-----------------------------------------
# Makefile for compiling UDL for EDEM
# oleh.baran@dem-solutions.com
#-----------------------------------------

SHELL = /bin/sh

SRCDIR=.

PLATF = `uname -i`
SDIR = /opt/DEMSolutions/EDEM_2.3/src
PDIR = ../plugins

BNAME = JKR
SRCF = C$(BNAME).cpp $(BNAME).cpp CCohesionList.cpp \
       CGeometryCurvatureList.cpp JkrCurvature.cpp
OBJ  = $(SRCF:.cpp=.o)
DEP  = $(OBJ:.o=.d)
DLL  = $(BNAME)_$(PLATF).so

# common flags
CXX      = g++
CPPFLAGS = -I$(SDIR)/Api/ContactModels \
           -I$(SDIR)/Api/Core \
           -I$(SDIR)/Misc
CXXFLAGS = -O2 -std=c++11 -Wall -Wextra -fPIC -MMD -MP
LDFLAGS  = -shared

.PHONY: dll install clean

dll: $(OBJ)
	$(CXX) $(LDFLAGS) -o $(DLL) $(notdir $(OBJ))

# compile object files for each cpp file
%.o: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

install: dll
	cp -f $(DLL) $(PDIR)/
	cp -f $(DLL) $(HOME)/EDEM_2.3.1/ContactModels/$(BNAME).so
	cp -f *_prefs.txt $(HOME)/EDEM_2.3.1/ContactModels/

clean:
	rm -f $(DLL) $(OBJ) $(DEP)

-include $(DEP)
