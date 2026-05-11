#pragma once
#include "CompetitionTypes.h"
#include <vector>
#include <set>
#include <algorithm>
#include <iostream>
#include <iomanip>


struct TargetWeights {
    double w_distance    = 0.50;  
    double w_heading     = 0.40;  
    double w_closing     = 0.30;  
    double w_rival_slow  = 0.20; 
    double w_hss_penalty = 0.60;  
    double w_altitude    = 0.15; 
};

struct TargetResult {
    bool         found = false;
    ScoredTarget best;
    std::string  reason;
    std::vector<ScoredTarget> all_scored; 
};

class TargetSelector {
public:
    double        max_distance_m = 200.0;
    TargetWeights weights;

    void setHSSZones(const std::vector<HSSZone>& zones) { hss_zones_ = zones; }

    TargetResult select(double my_lat, double my_lon, double my_alt,
                        double my_heading, double my_speed,
                        const std::vector<RivalUAV>& rivals)
    {
        TargetResult result;
        if (rivals.empty()) { result.reason = "Rakip yok"; return result; }
        std::vector<RivalUAV> near;
        for (auto& r : rivals) {
            double d = GeoUtils::haversine(my_lat, my_lon, r.iha_enlem, r.iha_boylam);
            if (d <= max_distance_m) near.push_back(r);
        }
        if (near.empty()) {
            result.reason = "Hicbir rakip " + std::to_string((int)max_distance_m) + "m icinde degil";
            return result;
        }

        // HSS bölgesi İÇİNDEKİ rakipleri ele — onlara giderken HSS'e gireriz.
        // Biz HSS dışındayken, HSS içindeki bir rakibi takip etmek mantıksız:
        // şartname uyarınca 30sn içinde girip çıksak bile riski almaya değmez,
        // ve rakip HSS sınırını koz olarak kullanıyor olabilir.
        std::vector<RivalUAV> outside_hss;
        int rivals_in_hss_count = 0;
        for (auto& r : near) {
            bool in_any_hss = false;
            for (auto& z : hss_zones_) {
                if (GeoUtils::isInsideHSS(r.iha_enlem, r.iha_boylam, z)) {
                    in_any_hss = true;
                    break;
                }
            }
            if (in_any_hss) {
                rivals_in_hss_count++;
            } else {
                outside_hss.push_back(r);
            }
        }
        if (rivals_in_hss_count > 0) {
            std::cout << "[Hedef] " << rivals_in_hss_count
                      << " rakip HSS icinde, secilemez.\n";
        }
        if (outside_hss.empty()) {
            result.reason = "Yakindaki tum rakipler HSS icinde";
            return result;
        }

        std::vector<RivalUAV> filtered;
        for (auto& r : outside_hss) {
            if (tracked_.find(r.takim_numarasi) == tracked_.end())
                filtered.push_back(r);
        }
        if (filtered.empty()) {
            std::cout << "[Hedef] Tum yakin (HSS disi) hedefler denenmis, sifirlaniyor\n";
            tracked_.clear();
            filtered = outside_hss;
        }

        std::vector<ScoredTarget> scored;
        for (auto& r : filtered) {
            ScoredTarget st;
            st.rival = r;
            st.distance_m = GeoUtils::haversine(my_lat, my_lon, r.iha_enlem, r.iha_boylam);//Mesafe
            double brng = GeoUtils::bearing(my_lat, my_lon, r.iha_enlem, r.iha_boylam); //Heading farkı hesaho
            st.heading_diff_deg = GeoUtils::headingDiff(my_heading, brng);
            double my_comp = my_speed * std::cos(GeoUtils::degToRad(st.heading_diff_deg)); //Kapanma hızı farkları burda
            double brng_r2me = GeoUtils::bearing(r.iha_enlem, r.iha_boylam, my_lat, my_lon);
            double rival_angle = GeoUtils::headingDiff(r.iha_yonelme, brng_r2me);
            double rival_comp = r.iha_hiz * std::cos(GeoUtils::degToRad(rival_angle));
            st.closing_speed = my_comp + rival_comp;
            st.altitude_diff_m = std::abs(my_alt - r.iha_irtifa); //İrtifa farkı burda
            double total_weight = weights.w_distance + weights.w_heading +
                                  weights.w_closing + weights.w_rival_slow +
                                  weights.w_hss_penalty + weights.w_altitude;
            if (total_weight < 0.001) total_weight = 1.0;

            double s = 0.0;
            double norm_dist = std::max(0.0, 1.0 - st.distance_m / max_distance_m);//Yakınlık: 0m=1.0, max_distance=0.0
            s += weights.w_distance * norm_dist;
            double norm_hdg = std::max(0.0, 1.0 - st.heading_diff_deg / 180.0); //Heading uyumu: 0°=1.0, 180°=0.0
            s += weights.w_heading * norm_hdg;
            double max_close = my_speed + r.iha_hiz + 1.0;
            double norm_cls = std::max(0.0, std::min(1.0,
                (st.closing_speed + max_close) / (2.0 * max_close)));
            s += weights.w_closing * norm_cls;
            double norm_slow = std::max(0.0, 1.0 - r.iha_hiz / 30.0);//Rakip yavaşlığı: 0 m/s=1.0, 30 m/s=0.0
            s += weights.w_rival_slow * norm_slow;
            double norm_hss = 1.0;// HSS cezası yok şu anlık bunu konuşalım, yolda HSS yoksa 1.0, varsa 0.0
            if (!hss_zones_.empty()) {
                if (GeoUtils::pathCrossesHSS(my_lat, my_lon, r.iha_enlem, r.iha_boylam, hss_zones_))
                    norm_hss = 0.0;
            }
            s += weights.w_hss_penalty * norm_hss;
            double norm_alt = std::max(0.0, 1.0 - st.altitude_diff_m / 50.0);// İrtifa benzerliği: 0m fark=1.0, 50m+ fark=0.0
            s += weights.w_altitude * norm_alt;
            st.score = s / total_weight;
            scored.push_back(st);
        }

        std::sort(scored.begin(), scored.end(),
                  [](auto& a, auto& b){ return a.score > b.score; });

        result.found = true;
        result.best  = scored[0];
        result.all_scored = scored;

        std::cout << "[Hedef] --- Puanlama Tablosu ---\n";
        for (size_t i = 0; i < scored.size() && i < 5; i++) {
            auto& t = scored[i];
            std::cout << "  " << (i == 0 ? ">>>" : "   ")
                      << " T" << t.rival.takim_numarasi
                      << " | " << std::fixed << std::setprecision(0) << t.distance_m << "m"
                      << " | hdg:" << std::setprecision(0) << t.heading_diff_deg << "deg"
                      << " | cls:" << std::setprecision(1) << t.closing_speed << "m/s"
                      << " | alt:" << std::setprecision(0) << t.altitude_diff_m << "m"
                      << " | PUAN:" << std::setprecision(3) << t.score
                      << "\n";
        }
        return result;
    }

    void markTracked(int team_no) {
        tracked_.insert(team_no);
        std::cout << "[Hedef] Takim " << team_no << " takip edildi olarak kaydedildi\n";
    }
    void clearTracked() { tracked_.clear(); }

private:
    std::set<int> tracked_;
    std::vector<HSSZone> hss_zones_;
};