////////////////////////////////////////////////////////////////////////
// Class:       HDF5Maker
// Plugin Type: analyzer (art v3_06_03)
// File:        HDF5Maker_module.cc
//
// Generated at Wed May  5 08:23:31 2021 by V Hewes using cetskelgen
// from cetlib version v3_11_01.
////////////////////////////////////////////////////////////////////////

#include "art/Framework/Core/EDAnalyzer.h"
#include "art/Framework/Core/ModuleMacros.h"
#include "messagefacility/MessageLogger/MessageLogger.h"

#include "larrecodnn/HDF5Maker/Tables/ChargeHitTable.h"
#include "larrecodnn/HDF5Maker/Tables/EDepTable.h"
#include "larrecodnn/HDF5Maker/Tables/EventTable.h"
#include "larrecodnn/HDF5Maker/Tables/FlashTable.h"
#include "larrecodnn/HDF5Maker/Tables/LDepTable.h"
#include "larrecodnn/HDF5Maker/Tables/NeutrinoTable.h"
#include "larrecodnn/HDF5Maker/Tables/OpHitTable.h"
#include "larrecodnn/HDF5Maker/Tables/ParticleTable.h"
#include "larrecodnn/HDF5Maker/Tables/SpacepointTable.h"

#include "hep_hpc/hdf5/File.hpp"

namespace nugraph {

  class HDF5Maker : public art::EDAnalyzer {
  public:
    explicit HDF5Maker(fhicl::ParameterSet const& p);
    ~HDF5Maker() noexcept {};

    HDF5Maker(HDF5Maker const&) = delete;
    HDF5Maker(HDF5Maker&&) = delete;
    HDF5Maker& operator=(HDF5Maker const&) = delete;
    HDF5Maker& operator=(HDF5Maker&&) = delete;

    void beginSubRun(art::SubRun const& sr) override;
    void endSubRun(art::SubRun const& /*sr*/) override;
    void analyze(art::Event const& e) override;

    void InitHDF5File(art::SubRun const& sr);
    void CloseHDF5File();

  private:
    std::vector<std::unique_ptr<ITable>> fTables; ///< Tables to write to HDF5
    hep_hpc::hdf5::File fFile;                    ///< output HDF5 file

    std::string fOutputName;

  }; // class HDF5Maker

  //-----------------------------------------------------------------------------
  HDF5Maker::HDF5Maker(fhicl::ParameterSet const& p)
    : EDAnalyzer{p}, fOutputName(p.get<std::string>("OutputName"))
  {
    // Labels default to empty: a table whose label is missing or empty is skipped
    std::string const nu_label = p.get<std::string>("NuLabel", "");
    std::string const charge_hit_label = p.get<std::string>("ChargeHitLabel", "");
    std::string const op_hit_label = p.get<std::string>("OpHitLabel", "");
    std::string const flash_label = p.get<std::string>("FlashLabel", "");
    std::string const sp_label = p.get<std::string>("SpacepointLabel", "");

    // Add a table only if it is enabled in the configuration and all of its
    // required input labels are non-empty
    auto addTable = [&](std::string const& name,
                        std::string const& enableKey,
                        std::vector<std::string> const& labels,
                        auto make) {
      if (!p.get<bool>(enableKey, true)) {
        mf::LogInfo("HDF5Maker") << "Table " << name << " disabled by " << enableKey;
        return;
      }
      for (std::string const& label : labels) {
        if (label.empty()) {
          mf::LogInfo("HDF5Maker") << "Table " << name << " skipped: required input label is empty";
          return;
        }
      }
      fTables.push_back(make());
    };

    fTables.push_back(std::make_unique<EventTable>());
    addTable("ChargeHitTable", "WriteChargeHits", {charge_hit_label}, [&] {
      return std::make_unique<ChargeHitTable>(charge_hit_label);
    });
    addTable("OpHitTable", "WriteOpHits", {op_hit_label, flash_label}, [&] {
      return std::make_unique<OpHitTable>(op_hit_label, flash_label);
    });
    addTable("FlashTable", "WriteFlashes", {flash_label}, [&] {
      return std::make_unique<FlashTable>(flash_label);
    });
    addTable("SpacepointTable", "WriteSpacepoints", {sp_label}, [&] {
      return std::make_unique<SpacepointTable>(sp_label);
    });
    addTable("NeutrinoTable", "WriteNeutrinos", {nu_label}, [&] {
      return std::make_unique<NeutrinoTable>(nu_label);
    });
    addTable("EDepTable", "WriteEDeps", {charge_hit_label}, [&] {
      return std::make_unique<EDepTable>(charge_hit_label);
    });
    addTable("ParticleTable", "WriteParticles", {charge_hit_label}, [&] {
      return std::make_unique<ParticleTable>(charge_hit_label);
    });
    addTable("LDepTable", "WriteLDeps", {op_hit_label}, [&] {
      return std::make_unique<LDepTable>(op_hit_label);
    });

  } // HDF5Maker constructor

  //-----------------------------------------------------------------------------
  void HDF5Maker::beginSubRun(art::SubRun const& sr)
  {
    InitHDF5File(sr);
  } // function HDF5Maker::beginSubRun

  //-----------------------------------------------------------------------------
  void HDF5Maker::endSubRun(art::SubRun const& /*sr*/)
  {
    CloseHDF5File();
  } // function HDF5Maker::beginSubRun

  //-----------------------------------------------------------------------------
  void HDF5Maker::analyze(art::Event const& evt)
  {
    // fill tables from art record and write to HDF5 file
    for (std::unique_ptr<ITable> const& table : fTables) {
      table->Fill(evt);
      table->WriteNtuple();
    } // for table

  } // function HDF5Maker::analyze

  //-----------------------------------------------------------------------------
  void HDF5Maker::InitHDF5File(art::SubRun const& sr)
  {
    // Open HDF5 output
    std::ostringstream fileName;
    fileName << fOutputName << "_r" << std::setfill('0') << std::setw(5) << sr.run() << "_s"
             << std::setfill('0') << std::setw(5) << sr.subRun() << ".h5";
    fFile = hep_hpc::hdf5::File(fileName.str(), H5F_ACC_TRUNC);

    // initialize ntuples for each table
    for (std::unique_ptr<ITable>& table : fTables) {
      table->InitNtuple(fFile);
    } // for table

  } // function HDF5Maker::InitHDF5File

  //-----------------------------------------------------------------------------
  void HDF5Maker::CloseHDF5File()
  {
    for (std::unique_ptr<ITable>& table : fTables) {
      table->DestroyNtuple();
    } // for table
    fFile.close();
  } // function HDF5Maker::InitHDF5File

  DEFINE_ART_MODULE(HDF5Maker)

} // namespace nugraph
