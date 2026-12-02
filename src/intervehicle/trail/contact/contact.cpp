#include <cmath>

#include <goby/middleware/marshalling/protobuf.h>

#include <goby/time/system_clock.h>
#include <goby/zeromq/application/single_thread.h>

#include "config.pb.h"
#include "trail.h"

using Base = goby::zeromq::SingleThreadApplication<goby3_examples::trail::ContactConfig>;

// A ferry running back and forth across the survey area, as the USV's AIS receiver hears it:
// published on the USV as a trail::Contact for its helm to avoid, and relayed to the topside
// for the Map tab's Contacts layer
class Contact : public Base
{
  public:
    Contact()
        : Base(1 * boost::units::si::hertz),
          start_(goby::time::SystemClock::now<goby::time::SITime>())
    {
    }

  private:
    void loop() override
    {
        const double dx = cfg().end_x() - cfg().start_x(), dy = cfg().end_y() - cfg().start_y();
        const double leg = std::hypot(dx, dy);
        const double elapsed =
            (goby::time::SystemClock::now<goby::time::SITime>() - start_).value();
        double along = std::fmod(cfg().speed() * elapsed, 2 * leg);
        const bool outbound = along < leg;
        if (!outbound)
            along = 2 * leg - along;

        goby3_examples::trail::Contact contact;
        contact.set_name(cfg().name());
        contact.set_x(cfg().start_x() + dx * along / leg);
        contact.set_y(cfg().start_y() + dy * along / leg);
        // degrees clockwise from north
        double course = std::atan2(outbound ? dx : -dx, outbound ? dy : -dy) * 180 / M_PI;
        contact.set_course(course < 0 ? course + 360 : course);
        contact.set_speed(cfg().speed());
        interprocess()
            .publish<trail::groups::contact, trail::Contact,
                     goby::middleware::MarshallingScheme::PROTOBUF>(contact);
    }

    goby::time::SITime start_;
};

int main(int argc, char* argv[]) { return goby::run<Contact>(argc, argv); }
