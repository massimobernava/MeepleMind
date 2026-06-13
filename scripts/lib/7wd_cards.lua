--- 7wd_cards.lua
-- Database completo per 7 Wonders Duel con sistema di Catene (Chain)

local CardsDB = {
    -- EPOCA I (23 Carte)
    epoca1 = {
        -- Risorse Marroni
        { id = "Cava_1", nome = "Cava", tipo = "marrone", costo = { monete = 0 }, effetto = { risorse = { pietra = 1 } } },
        { id = "Cava_2", nome = "Cava", tipo = "marrone", costo = { monete = 0 }, effetto = { risorse = { pietra = 1 } } },
        { id = "Fornace_1", nome = "Fornace", tipo = "marrone", costo = { monete = 0 }, effetto = { risorse = { argilla = 1 } } },
        { id = "Fornace_2", nome = "Fornace", tipo = "marrone", costo = { monete = 0 }, effetto = { risorse = { argilla = 1 } } },
        { id = "Segheria_1", nome = "Segheria", tipo = "marrone", costo = { monete = 0 }, effetto = { risorse = { legno = 1 } } },
        { id = "Segheria_2", nome = "Segheria", tipo = "marrone", costo = { monete = 0 }, effetto = { risorse = { legno = 1 } } },
        
        -- Risorse Grigie
        { id = "Vetreria", nome = "Vetreria", tipo = "grigio", costo = { monete = 0 }, effetto = { risorse = { vetro = 1 } } },
        { id = "Pressoio", nome = "Pressoio", tipo = "grigio", costo = { monete = 0 }, effetto = { risorse = { papiro = 1 } } },

        -- Blu (Punti Vittoria + Chain)
        { id = "Altare", nome = "Altare", tipo = "blu", costo = { monete = 0 }, effetto = { punti = 3 }, fornisce_simbolo = "Luna" },
        { id = "Teatro", nome = "Teatro", tipo = "blu", costo = { monete = 0 }, effetto = { punti = 3 }, fornisce_simbolo = "Maschera" },
        { id = "Bagni", nome = "Bagni", tipo = "blu", costo = { pietra = 1 }, effetto = { punti = 3 }, fornisce_simbolo = "Goccia" },

        -- Verdi (Scienza + Chain)
        { id = "Scriptorium", nome = "Scriptorium", tipo = "verde", costo = { monete = 0 }, effetto = { simbolo_scienza = "piuma" }, fornisce_simbolo = "Libro" },
        { id = "Farmacia", nome = "Farmacia", tipo = "verde", costo = { monete = 0 }, effetto = { simbolo_scienza = "ruota" }, fornisce_simbolo = "Bilancia" },
        { id = "Officina", nome = "Officina", tipo = "verde", costo = { papiro = 1 }, effetto = { simbolo_scienza = "ingranaggio", punti = 1 }, fornisce_simbolo = "Torre" },

        -- Gialle (Commercio)
        { id = "Riserva_Pietra", nome = "Riserva di Pietra", tipo = "giallo", costo = { monete = 3 }, effetto = { sconto_commerciale = { pietra = true } } },
        { id = "Riserva_Argilla", nome = "Riserva di Argilla", tipo = "giallo", costo = { monete = 3 }, effetto = { sconto_commerciale = { argilla = true } } },
        { id = "Riserva_Legno", nome = "Riserva di Legno", tipo = "giallo", costo = { monete = 3 }, effetto = { sconto_commerciale = { legno = true } } },
        { id = "Mercato", nome = "Mercato", tipo = "giallo", costo = { monete = 0 }, effetto = { produzione_scelta = { vetro = 1, papiro = 1 } } },
        { id = "Taverna", nome = "Taverna", tipo = "giallo", costo = { monete = 0 }, effetto = { guadagno_immediato = 4 } },

        -- Rosse (Militari + Chain)
        { id = "Posto_Guardia_1", nome = "Posto di Guardia", tipo = "rosso", costo = { monete = 0 }, effetto = { scudi = 1 } },
        { id = "Posto_Guardia_2", nome = "Posto di Guardia", tipo = "rosso", costo = { monete = 0 }, effetto = { scudi = 1 } },
        { id = "Stalle", nome = "Stalle", tipo = "rosso", costo = { argilla = 1 }, effetto = { scudi = 1 }, fornisce_simbolo = "Cavallo" },
        { id = "Presidio", nome = "Presidio", tipo = "rosso", costo = { legno = 1 }, effetto = { scudi = 1 }, fornisce_simbolo = "Fulmine" }
    },

    -- EPOCA II (23 Carte)
    epoca2 = {
        -- Risorse Avanzate
        { id = "Gru", nome = "Gru", tipo = "marrone", costo = { monete = 2 }, effetto = { risorse = { pietra = 2 } } },
        { id = "Mattonaia", nome = "Mattonaia", tipo = "marrone", costo = { monete = 2 }, effetto = { risorse = { argilla = 2 } } },
        { id = "Sega", nome = "Sega", tipo = "marrone", costo = { monete = 2 }, effetto = { risorse = { legno = 2 } } },
        { id = "Soffieria", nome = "Soffieria", tipo = "grigio", costo = { monete = 2 }, effetto = { risorse = { vetro = 2 } } },
        { id = "Essiccatoio", nome = "Essiccatoio", tipo = "grigio", costo = { monete = 2 }, effetto = { risorse = { papiro = 2 } } },

        -- Blu (Catene Attive)
        { id = "Statua", nome = "Statua", tipo = "blu", costo = { argilla = 2 }, effetto = { punti = 4 }, gratis_con = "Maschera" },
        { id = "Tempio", nome = "Tempio", tipo = "blu", costo = { legno = 1, papiro = 1 }, effetto = { punti = 4 }, gratis_con = "Luna", fornisce_simbolo = "Sole" },
        { id = "Acquedotto", nome = "Acquedotto", tipo = "blu", costo = { pietra = 3 }, effetto = { punti = 5 }, gratis_con = "Goccia" },
        { id = "Rostri", nome = "Rostri", tipo = "blu", costo = { monete = 0 }, effetto = { punti = 3 } },

        -- Verdi (Catene Attive)
        { id = "Biblioteca", nome = "Biblioteca", tipo = "verde", costo = { pietra = 1, legno = 1, vetro = 1 }, effetto = { simbolo_scienza = "piuma", punti = 2 }, gratis_con = "Libro" },
        { id = "Dispensario", nome = "Dispensario", tipo = "verde", costo = { argilla = 2, vetro = 1 }, effetto = { simbolo_scienza = "ingranaggio", punti = 2 }, gratis_con = "Ingranaggio" },
        { id = "Scuola", nome = "Scuola", tipo = "verde", costo = { papiro = 1, monete = 2 }, effetto = { simbolo_scienza = "ruota", punti = 1 }, fornisce_simbolo = "Arpa" },
        { id = "Laboratorio", nome = "Laboratorio", tipo = "verde", costo = { legno = 1, vetro = 1 }, effetto = { simbolo_scienza = "bilancia", punti = 1 }, gratis_con = "Bilancia", fornisce_simbolo = "Lampada" },

        -- Rosse (Militari e Catene)
        { id = "Scuderie", nome = "Scuderie", tipo = "rosso", costo = { argilla = 1, legno = 1 }, effetto = { scudi = 2 }, gratis_con = "Cavallo" },
        { id = "Caserma", nome = "Caserma", tipo = "rosso", costo = { monete = 3 }, effetto = { scudi = 2 }, gratis_con = "Fulmine" },
        { id = "Arcieri", nome = "Arcieri", tipo = "rosso", costo = { pietra = 1, legno = 1, papiro = 1 }, effetto = { scudi = 2 } },
        { id = "Campo_Parata", nome = "Campo da Parata", tipo = "rosso", costo = { argilla = 2, vetro = 1 }, effetto = { scudi = 2 } },
        { id = "Muro", nome = "Muro", tipo = "rosso", costo = { pietra = 2 }, effetto = { scudi = 2 }, fornisce_simbolo = "Elmo" },
        { id = "Circo", nome = "Circo", tipo = "rosso", costo = { argilla = 2, pietra = 2 }, effetto = { scudi = 2 }, fornisce_simbolo = "Torre" }
    },

    -- EPOCA III (Catene Finali)
    epoca3 = {
        -- Blu
        { id = "Senato", nome = "Senato", tipo = "blu", costo = { argilla = 2, pietra = 1, papiro = 1 }, effetto = { punti = 8 } },
        { id = "Pantheon", nome = "Pantheon", tipo = "blu", costo = { argilla = 1, legno = 1, papiro = 2 }, effetto = { punti = 7 }, gratis_con = "Sole" },
        { id = "Giardini", nome = "Giardini", tipo = "blu", costo = { argilla = 2, legno = 2 }, effetto = { punti = 6 } },
        { id = "Palazzo", nome = "Palazzo", tipo = "blu", costo = { pietra = 2, legno = 1, vetro = 1, papiro = 1 }, effetto = { punti = 7 } },
        
        -- Verdi
        { id = "Universita", nome = "Università", tipo = "verde", costo = { argilla = 1, vetro = 1, papiro = 1 }, effetto = { simbolo_scienza = "bilancia", punti = 3 }, gratis_con = "Arpa" },
        { id = "Osservatorio", nome = "Osservatorio", tipo = "verde", costo = { pietra = 1, papiro = 1, vetro = 1 }, effetto = { simbolo_scienza = "ruota", punti = 2 }, gratis_con = "Lampada" },
        
        -- Rosse
        { id = "Pretorio", nome = "Pretorio", tipo = "rosso", costo = { monete = 8 }, effetto = { scudi = 3 }, gratis_con = "Elmo" },
        { id = "Cameramento", nome = "Cameramento", tipo = "rosso", costo = { monete = 0 }, effetto = { scudi = 3 }, gratis_con = "Torre" }
    },

    -- MERAVIGLIE (12 Carte)
    meraviglie = {
        { id = "Via_Appia", nome = "La Via Appia", costo = { pietra = 2, argilla = 2, papiro = 1 }, effetto = { punti = 3, monete = 3, scarta_monete_avversario = 3, turno_extra = true } },
        { id = "Circo_Massimo", nome = "Il Circo Massimo", costo = { pietra = 2, vetro = 1, legno = 1 }, effetto = { scudi = 1, scarta_grigia_avversario = true } },
        { id = "Colosso", nome = "Il Colosso", costo = { argilla = 3, vetro = 1 }, effetto = { scudi = 2 } },
        { id = "Grande_Biblioteca", nome = "La Grande Biblioteca", costo = { legno = 3, vetro = 1, papiro = 1 }, effetto = { punti = 4, gettoni_progresso_scelta = true } },
        { id = "Grande_Faro", nome = "Il Grande Faro", costo = { legno = 1, argilla = 1, papiro = 2 }, effetto = { punti = 4, produzione_scelta = { legno = 1, argilla = 1, pietra = 1 } } },
        { id = "Giardini_Pensili", nome = "I Giardini Pensili", costo = { legno = 2, vetro = 1, papiro = 1 }, effetto = { punti = 3, monete = 6, turno_extra = true } },
        { id = "Mausoleo", nome = "Il Mausoleo", costo = { argilla = 2, vetro = 2, papiro = 1 }, effetto = { punti = 2, pesca_scarti = true } },
        { id = "Pireo", nome = "Il Pireo", costo = { legno = 2, pietra = 1, papiro = 1 }, effetto = { punti = 2, produzione_scelta = { vetro = 1, papiro = 1 }, turno_extra = true } },
        { id = "Piramidi", nome = "Le Piramidi", costo = { pietra = 3, papiro = 1 }, effetto = { punti = 9 } },
        { id = "Sfinge", nome = "La Sfinge", costo = { pietra = 1, vetro = 2, papiro = 1 }, effetto = { punti = 6, turno_extra = true } },
        { id = "Statua_Zeus", nome = "La Statua di Zeus", costo = { pietra = 1, argilla = 1, legno = 1, papiro = 2 }, effetto = { scudi = 1, scarta_marrone_avversario = true } },
        { id = "Tempio_Artemide", nome = "Il Tempio di Artemide", costo = { vetro = 1, papiro = 1, pietra = 1, legno = 1 }, effetto = { punti = 0, monete = 12, turno_extra = true } }
    }
}

return CardsDB