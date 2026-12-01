#include <chrono>
#include <cmath>
#include <map>

#include <goby/middleware/marshalling/dccl.h>
#include <goby/middleware/marshalling/protobuf.h>

#include <goby/middleware/frontseat/groups.h>
#include <goby/middleware/map/groups.h>
#include <goby/middleware/protobuf/map.pb.h>
#include <goby/zeromq/application/single_thread.h>

#include "config.pb.h"
#include "trail.h"

using goby::glog;
using Base = goby::zeromq::SingleThreadApplication<goby3_examples::trail::TopsideManagerConfig>;

// Republishes every vehicle's position received over the satellite link as a NodeStatus on the
// interprocess layer, where topside tools such as goby_liaison's Map tab pick it up, with a
// LinkReport saying how it arrived and, for an AUV, a line showing its acoustic link; and
// republishes the contacts the USV's AIS receiver hears
class TopsideManager : public Base
{
  public:
    TopsideManager()
    {
        goby::middleware::intervehicle::protobuf::TransporterConfig intervehicle_cfg;
        intervehicle_cfg.add_publisher_id(cfg().usv_modem_id());

        auto& buffer = *intervehicle_cfg.mutable_buffer();
        buffer.set_ack_required(false);
        buffer.set_max_queue(1);
        buffer.set_newest_first(true);
        intervehicle().subscribe<trail::groups::usv_nav, trail::NavigationReport>(
            [this](const trail::NavigationReport& nav)
            { republish(nav, goby3_examples::trail::LinkReport::SATELLITE); },
            trail::nav_subscriber(intervehicle_cfg));

        // commands from goby_liaison's Map tab, to the USV over the satellite link
        interprocess()
            .subscribe<trail::groups::command, trail::Command,
                       goby::middleware::MarshallingScheme::PROTOBUF>(
                [this](const trail::Command& command)
                {
                    const auto max_points = trail::Command::descriptor()
                                                ->FindFieldByName("survey_point")
                                                ->options()
                                                .GetExtension(dccl::field)
                                                .max_repeat();
                    if (command.survey_point_size() > max_points)
                    {
                        glog.is_warn() &&
                            glog << "Not sending a survey of " << command.survey_point_size()
                                 << " points; the most is " << max_points << std::endl;
                        return;
                    }
                    glog.is_verbose() && glog << "Sending " << command.ShortDebugString()
                                              << std::endl;
                    if (command.kind() == trail::Command::NEW_SURVEY)
                        draw_survey(command);
                    // only one group carries commands, so the message need not say which
                    intervehicle().publish<trail::groups::command_link>(
                        command, goby::middleware::Publisher<trail::Command>(
                                     {}, [](trail::Command&, const goby::middleware::Group&) {}));
                });

        // the newest of each contact the USV's AIS receiver hears, for the Map tab
        goby::middleware::protobuf::TransporterConfig contact_subscriber;
        *contact_subscriber.mutable_intervehicle() = intervehicle_cfg;
        intervehicle().subscribe<trail::groups::contact_link, trail::Contact>(
            [this](const trail::Contact& contact)
            {
                interprocess()
                    .publish<trail::groups::contact, trail::Contact,
                             goby::middleware::MarshallingScheme::PROTOBUF>(contact);
            },
            goby::middleware::Subscriber<trail::Contact>(contact_subscriber,
                                                         [](const trail::Contact&)
                                                         { return trail::groups::contact_link; }));

        // relayed AUV reports interleave, so keep them all rather than only the newest
        buffer.set_ack_required(true);
        buffer.set_max_queue(10);
        buffer.set_newest_first(false);
        intervehicle().subscribe<trail::groups::auv_nav, trail::NavigationReport>(
            [this](const trail::NavigationReport& nav)
            { republish(nav, goby3_examples::trail::LinkReport::ACOUSTIC_VIA_USV); },
            trail::nav_subscriber(intervehicle_cfg));
    }

  private:
    void republish(const trail::NavigationReport& nav, goby3_examples::trail::LinkReport::Link link)
    {
        auto status = trail::to_node_status(nav, geodesy());
        glog.is_verbose() && glog << status.ShortDebugString() << std::endl;
        interprocess().publish<goby::middleware::frontseat::groups::node_status>(status);

        // in real time, as the Map tab shows each vehicle's age
        const auto now = std::chrono::steady_clock::now();
        goby3_examples::trail::LinkReport report;
        report.set_name(status.name());
        report.set_link(link);
        auto previous = last_report_.find(status.name());
        if (previous != last_report_.end())
            report.set_interval(
                std::round(std::chrono::duration<double>(now - previous->second).count() * 10) /
                10);
        last_report_[status.name()] = now;
        interprocess().publish<trail::groups::link>(report);

        if (link == goby3_examples::trail::LinkReport::ACOUSTIC_VIA_USV)
            draw_acoustic_link(status.name());
    }

    // A line from the USV to the AUV for the Map tab. Both ends follow their vehicles, each report
    // replaces it (same id), and it expires when the AUV has not been heard for a while.
    void draw_acoustic_link(const std::string& auv)
    {
        goby::middleware::protobuf::map::Feature feature;
        feature.set_id("acoustic_link_" + auv);
        feature.set_layer("Acoustic links");
        feature.set_entity(auv);
        feature.set_duration(30);
        auto& style = *feature.mutable_style();
        style.set_stroke("#1c9fcb");
        style.set_stroke_width(1.5);
        style.set_opacity(0.8);
        style.set_dashed(true);
        auto& path = *feature.add_part()->mutable_path();
        path.add_point()->set_relative_to("usv");
        path.add_point()->set_relative_to(auv);
        interprocess().publish<goby::middleware::map::groups::feature>(feature);
    }

    // Replaces the Map tab's survey line (configured with the same id) with the one sent
    void draw_survey(const trail::Command& command)
    {
        goby::middleware::protobuf::map::Feature feature;
        feature.set_id("survey");
        feature.set_label("Survey line");
        feature.set_layer("Mission");
        auto& style = *feature.mutable_style();
        style.set_stroke("#e36034");
        style.set_stroke_width(1.5);
        style.set_opacity(0.7);
        auto& path = *feature.add_part()->mutable_path();
        for (const auto& survey_point : command.survey_point())
        {
            auto& point = *path.add_point();
            point.set_x(survey_point.x());
            point.set_y(survey_point.y());
        }
        interprocess().publish<goby::middleware::map::groups::feature>(feature);
    }

    std::map<std::string, std::chrono::steady_clock::time_point> last_report_;
};

int main(int argc, char* argv[]) { return goby::run<TopsideManager>(argc, argv); }
