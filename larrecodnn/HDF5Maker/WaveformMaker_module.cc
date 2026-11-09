////////////////////////////////////////////////////////////////////////
// Class:       WaveformMaker
// Plugin Type: analyzer
// File:        WaveformMaker_module.cc
//
// Companion to HDF5Maker: writes the deconvolved wire signals, hit charge
// sums and simulated channel truth of each event to its own HDF5 file, in
// the same table layout (hep_hpc Ntuples, one row per entry), so that hits
// can be rebuilt or re-integrated offline:
//   hits_<label>      every recob::Hit of each HitLabels product, in product
//                     order (ch_id joins to HDF5Maker's chargehits for the
//                     same label), with Integral and both summed ADCs
//   (labels such as "tpcrawdecoder:gauss" give tables rois_tpcrawdecoder_gauss)
//   rois_<label>      every region of interest of each WireLabels product:
//                     channel, first tick, number of samples, and the offset
//                     of its first sample in samples_<label>
//   samples_<label>   the ROI samples, concatenated in rois_<label> order
//   simchannels       sim::SimChannel IDEs of SimChannelLabel: channel, TDC,
//                     track ID, electrons at the readout, energy, position
//   channelmap        (WriteChannelMap only) every wire of every channel:
//                     channel, cryostat, tpc, plane, wire. Induction channels
//                     wrap around the APA, so one channel has wires on both
//                     faces; a ROI's wire (and TPC) is ambiguous until
//                     disambiguated, as hitfd does for hits.
////////////////////////////////////////////////////////////////////////

#include "art/Framework/Core/EDAnalyzer.h"
#include "art/Framework/Core/ModuleMacros.h"
#include "art/Framework/Principal/Event.h"
#include "art/Framework/Principal/SubRun.h"
#include "art/Framework/Services/Registry/ServiceHandle.h"
#include "larcore/Geometry/WireReadout.h"
#include "lardataobj/RecoBase/Hit.h"
#include "lardataobj/RecoBase/Wire.h"
#include "lardataobj/Simulation/SimChannel.h"

#include "larrecodnn/HDF5Maker/Tables/Table.h"

#include "hep_hpc/hdf5/File.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace nugraph {

  using ULong = unsigned long long;

  class HitSumTable : public Table<unsigned int /*run*/,
                                   unsigned int /*subrun*/,
                                   unsigned int /*event*/,
                                   unsigned int /*ch_id*/,
                                   unsigned int /*channel*/,
                                   unsigned int /*tpc_id*/,
                                   unsigned int /*plane*/,
                                   unsigned int /*wire*/,
                                   int /*start_tick*/,
                                   int /*end_tick*/,
                                   float /*peak_time*/,
                                   float /*rms*/,
                                   float /*integral*/,
                                   float /*hit_summed_adc*/,
                                   float /*roi_summed_adc*/,
                                   int /*multiplicity*/,
                                   int /*local_index*/
                                   > {
  public:
    HitSumTable(std::string const& label)
      : Table("hits_" + label,
              {"run", "subrun", "event", "ch_id", "channel", "tpc_id", "plane", "wire", "start_tick",
               "end_tick", "peak_time", "rms", "integral", "hit_summed_adc", "roi_summed_adc",
               "multiplicity", "local_index"})
      , fLabel(label)
    {}

    void Fill(art::Event const& evt) override
    {
      art::EventID const& id = evt.id();
      auto hits = evt.getHandle<std::vector<recob::Hit>>(fLabel);
      for (size_t ch_id = 0; ch_id < hits->size(); ++ch_id) {
        recob::Hit const& hit = hits->at(ch_id);
        geo::WireID const wireid = hit.WireID();
        fData.push_back({id.run(), id.subRun(), id.event(), static_cast<unsigned int>(ch_id),
                         hit.Channel(), wireid.TPC, wireid.Plane, wireid.Wire,
                         static_cast<int>(hit.StartTick()), static_cast<int>(hit.EndTick()),
                         hit.PeakTime(), hit.RMS(), hit.Integral(), hit.HitSummedADC(),
                         hit.ROISummedADC(), static_cast<int>(hit.Multiplicity()),
                         static_cast<int>(hit.LocalIndex())});
      } // for hit
    }

  private:
    std::string fLabel;
  }; // class HitSumTable

  class SampleTable : public Table<float /*adc*/> {
  public:
    SampleTable(std::string const& label) : Table("samples_" + label, {"adc"}) {}
    void Fill(art::Event const&) override {} // filled by RoiTable
    void Add(float adc) { fData.push_back({adc}); }
  }; // class SampleTable

  class RoiTable : public Table<unsigned int /*run*/,
                                unsigned int /*subrun*/,
                                unsigned int /*event*/,
                                unsigned int /*channel*/,
                                unsigned int /*start_tick*/,
                                unsigned int /*n_samples*/,
                                ULong /*offset*/
                                > {
  public:
    RoiTable(std::string const& name, std::string const& label, SampleTable& samples)
      : Table("rois_" + name,
              {"run", "subrun", "event", "channel", "start_tick", "n_samples", "offset"})
      , fLabel(label)
      , fSamples(samples)
    {}

    void Fill(art::Event const& evt) override
    {
      art::EventID const& id = evt.id();
      auto wires = evt.getHandle<std::vector<recob::Wire>>(fLabel);
      for (recob::Wire const& wire : *wires) {
        for (auto const& range : wire.SignalROI().get_ranges()) {
          auto const& data = range.data();
          fData.push_back({id.run(), id.subRun(), id.event(), wire.Channel(),
                           static_cast<unsigned int>(range.begin_index()),
                           static_cast<unsigned int>(data.size()), fOffset});
          for (float adc : data)
            fSamples.Add(adc);
          fOffset += data.size();
        } // for region of interest
      }   // for wire
    }

    void InitNtuple(hep_hpc::hdf5::File& file) override
    {
      fOffset = 0; // offsets count from the start of this file's samples table
      Table::InitNtuple(file);
    }

  private:
    std::string fLabel;
    SampleTable& fSamples;
    ULong fOffset{0};
  }; // class RoiTable

  class SimChannelTable : public Table<unsigned int /*run*/,
                                       unsigned int /*subrun*/,
                                       unsigned int /*event*/,
                                       unsigned int /*channel*/,
                                       unsigned int /*tdc*/,
                                       int /*g4_id*/,
                                       float /*electrons*/,
                                       float /*energy*/,
                                       float /*x*/,
                                       float /*y*/,
                                       float /*z*/
                                       > {
  public:
    SimChannelTable(std::string const& label)
      : Table("simchannels",
              {"run", "subrun", "event", "channel", "tdc", "g4_id", "electrons", "energy", "x", "y",
               "z"})
      , fLabel(label)
    {}

    void Fill(art::Event const& evt) override
    {
      art::EventID const& id = evt.id();
      auto simchannels = evt.getHandle<std::vector<sim::SimChannel>>(fLabel);
      for (sim::SimChannel const& sc : *simchannels) {
        for (auto const& [tdc, ides] : sc.TDCIDEMap()) {
          for (sim::IDE const& ide : ides) {
            fData.push_back({id.run(), id.subRun(), id.event(), sc.Channel(),
                             static_cast<unsigned int>(tdc), ide.trackID, ide.numElectrons,
                             ide.energy, ide.x, ide.y, ide.z});
          } // for energy deposit
        }   // for tick
      }     // for channel
    }

  private:
    std::string fLabel;
  }; // class SimChannelTable

  class ChannelMapTable : public Table<unsigned int /*channel*/,
                                       unsigned int /*cryostat*/,
                                       unsigned int /*tpc_id*/,
                                       unsigned int /*plane*/,
                                       unsigned int /*wire*/
                                       > {
  public:
    ChannelMapTable() : Table("channelmap", {"channel", "cryostat", "tpc_id", "plane", "wire"}) {}

    void Fill(art::Event const&) override
    {
      if (fDone) return;
      auto const& wireReadout = art::ServiceHandle<geo::WireReadout>()->Get();
      for (unsigned int ch = 0; ch < wireReadout.Nchannels(); ++ch) {
        for (geo::WireID const& w : wireReadout.ChannelToWire(ch)) {
          fData.push_back({ch, w.Cryostat, w.TPC, w.Plane, w.Wire});
        } // for wire on channel
      }   // for channel
      fDone = true;
    }

  private:
    bool fDone{false};
  }; // class ChannelMapTable

  class WaveformMaker : public art::EDAnalyzer {
  public:
    explicit WaveformMaker(fhicl::ParameterSet const& p);
    ~WaveformMaker() noexcept {};

    void beginSubRun(art::SubRun const& sr) override;
    void endSubRun(art::SubRun const&) override;
    void analyze(art::Event const& e) override;

  private:
    std::vector<std::unique_ptr<SampleTable>> fSampleTables; ///< owned here, filled by RoiTables
    std::vector<std::unique_ptr<ITable>> fTables;            ///< tables to write to HDF5
    hep_hpc::hdf5::File fFile;                               ///< output HDF5 file
    std::string fOutputName;
  }; // class WaveformMaker

  //-----------------------------------------------------------------------------
  WaveformMaker::WaveformMaker(fhicl::ParameterSet const& p)
    : EDAnalyzer{p}, fOutputName(p.get<std::string>("OutputName"))
  {
    for (std::string const& label : p.get<std::vector<std::string>>("HitLabels"))
      fTables.push_back(std::make_unique<HitSumTable>(label));
    for (std::string const& label : p.get<std::vector<std::string>>("WireLabels")) {
      // table names cannot contain ':'
      std::string name = label;
      std::replace(name.begin(), name.end(), ':', '_');
      fSampleTables.push_back(std::make_unique<SampleTable>(name));
      fTables.push_back(std::make_unique<RoiTable>(name, label, *fSampleTables.back()));
    }
    std::string const& sc_label = p.get<std::string>("SimChannelLabel", "");
    if (!sc_label.empty()) fTables.push_back(std::make_unique<SimChannelTable>(sc_label));
    if (p.get<bool>("WriteChannelMap", false))
      fTables.push_back(std::make_unique<ChannelMapTable>());
  } // WaveformMaker constructor

  //-----------------------------------------------------------------------------
  void WaveformMaker::beginSubRun(art::SubRun const& sr)
  {
    std::ostringstream fileName;
    fileName << fOutputName << "_r" << std::setfill('0') << std::setw(5) << sr.run() << "_s"
             << std::setfill('0') << std::setw(5) << sr.subRun() << ".h5";
    fFile = hep_hpc::hdf5::File(fileName.str(), H5F_ACC_TRUNC);
    for (auto& table : fSampleTables)
      table->InitNtuple(fFile);
    for (auto& table : fTables)
      table->InitNtuple(fFile);
  } // function WaveformMaker::beginSubRun

  //-----------------------------------------------------------------------------
  void WaveformMaker::endSubRun(art::SubRun const&)
  {
    for (auto& table : fTables)
      table->DestroyNtuple();
    for (auto& table : fSampleTables)
      table->DestroyNtuple();
    fFile.close();
  } // function WaveformMaker::endSubRun

  //-----------------------------------------------------------------------------
  void WaveformMaker::analyze(art::Event const& evt)
  {
    for (auto& table : fTables) {
      table->Fill(evt);
      table->WriteNtuple(true);
    }
    for (auto& table : fSampleTables)
      table->WriteNtuple(true); // the ROI tables filled them
  } // function WaveformMaker::analyze

  DEFINE_ART_MODULE(WaveformMaker)

} // namespace nugraph
