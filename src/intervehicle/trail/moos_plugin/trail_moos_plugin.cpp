#include <iomanip>
#include <limits>
#include <sstream>

#include <goby/middleware/marshalling/protobuf.h>

#include <goby/moos/middleware/moos_plugin_translator.h>
#include <goby/zeromq/application/multi_thread.h>

#include "trail.h"

using goby::glog;

namespace trail
{
// On an AUV: posts the USV's position as a MOOS NODE_REPORT, which BHV_Trail treats as a contact
class USVContactTranslation : public goby::moos::Translator
{
  public:
    USVContactTranslation(const goby::apps::moos::protobuf::GobyMOOSGatewayConfig& cfg)
        : goby::moos::Translator(cfg)
    {
        if (cfg.interprocess().platform() == "usv")
            return;
        goby()
            .interprocess()
            .subscribe<groups::usv_nav, NavigationReport,
                       goby::middleware::MarshallingScheme::PROTOBUF>(
                [this](const NavigationReport& nav) { post_node_report(nav); });
    }

  private:
    void post_node_report(const NavigationReport& nav)
    {
        using boost::units::quantity;
        namespace si = boost::units::si;

        // the report crossed the link unwarped; MOOS expects warped UNIX seconds
        double moos_time = goby::time::convert<goby::time::SITime>(
                               goby::time::SystemClock::warp(
                                   goby::time::convert<std::chrono::system_clock::time_point>(
                                       nav.time_with_units())))
                               .value();

        std::stringstream report;
        report << std::setprecision(std::numeric_limits<double>::digits10)
               << "NAME=" << vehicle_name(nav) << ","
               << "TYPE=" << NavigationReport::VehicleClass_Name(nav.type()) << ","
               << "TIME=" << moos_time << ","
               << "X=" << nav.x_with_units<quantity<si::length>>().value() << ","
               << "Y=" << nav.y_with_units<quantity<si::length>>().value() << ","
               << "DEPTH=" << -nav.z_with_units<quantity<si::length>>().value() << "," << "HDG="
               << nav.heading_with_units<quantity<boost::units::degree::plane_angle>>().value()
               << ","
               << "SPD=" << nav.speed_over_ground_with_units<quantity<si::velocity>>().value();

        glog.is_verbose() && glog << "NODE_REPORT: " << report.str() << std::endl;
        moos().comms().Notify("NODE_REPORT", report.str());
    }
};

// On the USV: sets the helm's DEPLOY, RETURN and RETURN_UPDATE from the topside's commands
// The contacts the USV's AIS receiver hears, as NODE_REPORTs for its helm's collision avoidance
class USVAISTranslation : public goby::moos::Translator
{
  public:
    USVAISTranslation(const goby::apps::moos::protobuf::GobyMOOSGatewayConfig& cfg)
        : goby::moos::Translator(cfg)
    {
        if (cfg.interprocess().platform() != "usv")
            return;
        goby()
            .interprocess()
            .subscribe<groups::contact, Contact, goby::middleware::MarshallingScheme::PROTOBUF>(
                [this](const Contact& contact) { post_node_report(contact); });
    }

  private:
    void post_node_report(const Contact& contact)
    {
        std::stringstream report;
        report << std::setprecision(std::numeric_limits<double>::digits10)
               << "NAME=" << contact.name() << ",TYPE=SHIP,"
               << "TIME=" << goby::time::SystemClock::now<goby::time::SITime>().value() << ","
               << "X=" << contact.x() << ",Y=" << contact.y() << ",HDG=" << contact.course()
               << ",SPD=" << contact.speed();
        glog.is_verbose() && glog << "NODE_REPORT: " << report.str() << std::endl;
        moos().comms().Notify("NODE_REPORT", report.str());
    }
};

class USVCommandTranslation : public goby::moos::Translator
{
  public:
    USVCommandTranslation(const goby::apps::moos::protobuf::GobyMOOSGatewayConfig& cfg)
        : goby::moos::Translator(cfg)
    {
        if (cfg.interprocess().platform() != "usv")
            return;
        goby()
            .interprocess()
            .subscribe<groups::command, Command, goby::middleware::MarshallingScheme::PROTOBUF>(
                [this](const Command& command) { post(command); });
    }

  private:
    void post(const Command& command)
    {
        glog.is_verbose() && glog << "Command: " << command.ShortDebugString() << std::endl;
        auto& comms = moos().comms();
        switch (command.kind())
        {
            case Command::STOP_SURVEY: comms.Notify("DEPLOY", "false"); break;
            case Command::RESUME_SURVEY:
                comms.Notify("RETURN", "false");
                comms.Notify("DEPLOY", "true");
                break;
            case Command::RETURN:
            {
                using boost::units::quantity;
                namespace si = boost::units::si;
                std::stringstream points;
                points << "points=" << command.return_x_with_units<quantity<si::length>>().value()
                       << "," << command.return_y_with_units<quantity<si::length>>().value();
                comms.Notify("RETURN_UPDATE", points.str());
                comms.Notify("RETURN", "true");
                comms.Notify("DEPLOY", "true");
                break;
            }
            case Command::NEW_SURVEY:
            {
                if (command.survey_point_size() == 0)
                    break;
                std::stringstream points;
                points << "points=";
                for (int i = 0, n = command.survey_point_size(); i < n; ++i)
                    points << (i ? ":" : "") << command.survey_point(i).x() << ","
                           << command.survey_point(i).y();
                comms.Notify("SURVEY_UPDATE", points.str());
                comms.Notify("RETURN", "false");
                comms.Notify("DEPLOY", "true");
                break;
            }
        }
    }
};
} // namespace trail

extern "C"
{
    void goby3_moos_gateway_load(
        goby::zeromq::MultiThreadApplication<goby::apps::moos::protobuf::GobyMOOSGatewayConfig>*
            handler)
    {
        handler->launch_thread<trail::USVContactTranslation>();
        handler->launch_thread<trail::USVCommandTranslation>();
        handler->launch_thread<trail::USVAISTranslation>();
    }

    void goby3_moos_gateway_unload(
        goby::zeromq::MultiThreadApplication<goby::apps::moos::protobuf::GobyMOOSGatewayConfig>*
            handler)
    {
        handler->join_thread<trail::USVContactTranslation>();
        handler->join_thread<trail::USVCommandTranslation>();
        handler->join_thread<trail::USVAISTranslation>();
    }
}
