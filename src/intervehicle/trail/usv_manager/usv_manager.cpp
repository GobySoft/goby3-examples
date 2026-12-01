#include <goby/middleware/marshalling/dccl.h>
#include <goby/middleware/marshalling/protobuf.h>

#include <goby/middleware/frontseat/groups.h>
#include <goby/zeromq/application/single_thread.h>

#include "config.pb.h"
#include "trail.h"

using goby::glog;
using Base = goby::zeromq::SingleThreadApplication<goby3_examples::trail::USVManagerConfig>;

// Sends the USV's position to the AUVs and topside, relays the AUVs' positions and the
// contacts its AIS receiver hears topside, and passes commands from the topside to its helm
class USVManager : public Base
{
  public:
    USVManager()
    {
        interprocess().subscribe<goby::middleware::frontseat::groups::node_status>(
            [this](const trail::NodeStatus& status)
            {
                intervehicle().publish<trail::groups::usv_nav>(
                    trail::to_dccl(status, cfg().vehicle_id(), geodesy()), trail::nav_publisher());
            });

        interprocess()
            .subscribe<trail::groups::contact, trail::Contact,
                       goby::middleware::MarshallingScheme::PROTOBUF>(
                [this](const trail::Contact& contact)
                {
                    // only one group carries contacts, so the message need not say which
                    intervehicle().publish<trail::groups::contact_link>(
                        contact, goby::middleware::Publisher<trail::Contact>(
                                     {}, [](trail::Contact&, const goby::middleware::Group&) {}));
                });

        // commands from the topside, for the helm through the MOOS gateway
        goby::middleware::intervehicle::protobuf::TransporterConfig command_cfg;
        command_cfg.add_publisher_id(cfg().topside_modem_id());
        command_cfg.mutable_buffer()->set_ack_required(true);
        goby::middleware::protobuf::TransporterConfig command_subscriber;
        *command_subscriber.mutable_intervehicle() = command_cfg;
        intervehicle().subscribe<trail::groups::command_link, trail::Command>(
            [this](const trail::Command& command)
            {
                glog.is_verbose() && glog << "Command: " << command.ShortDebugString() << std::endl;
                interprocess()
                    .publish<trail::groups::command, trail::Command,
                             goby::middleware::MarshallingScheme::PROTOBUF>(command);
            },
            // only one group carries commands
            goby::middleware::Subscriber<trail::Command>(command_subscriber,
                                                         [](const trail::Command&)
                                                         { return trail::groups::command_link; }));

        for (int auv_modem_id : cfg().auv_modem_id())
        {
            goby::middleware::intervehicle::protobuf::TransporterConfig intervehicle_cfg;
            intervehicle_cfg.add_publisher_id(auv_modem_id);
            auto& buffer = *intervehicle_cfg.mutable_buffer();
            buffer.set_ack_required(false);
            buffer.set_max_queue(1);
            buffer.set_newest_first(true);

            intervehicle().subscribe<trail::groups::auv_nav, trail::NavigationReport>(
                [this](const trail::NavigationReport& nav)
                {
                    glog.is_verbose() && glog << "Relaying " << nav.ShortDebugString() << std::endl;
                    intervehicle().publish<trail::groups::auv_nav>(nav, trail::nav_publisher());
                },
                trail::nav_subscriber(intervehicle_cfg));
        }
    }
};

int main(int argc, char* argv[]) { return goby::run<USVManager>(argc, argv); }
